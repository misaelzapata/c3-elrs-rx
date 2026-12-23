"""The pin assignment: the board's parser and checks, its serial commands, the output signals, and the
web page's copy of the same rules."""
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES, TESTS, BUILD = ROOT / "firmware" / "src", ROOT / "tests" / "firmware", ROOT / "build" / "pins"
BOARD_ONLY = r'#include "(esp_system|nvs)\.h"\n'
NODE = shutil.which("node")

# Each case: lines applied to the default map, the reply to each line, and the result of the check.
CASES = [
    ([], [], "OK"),
    (["CLEAR"], ["OK"], "OK"),
    (["CLEAR", "ADD 0 3 pwm 20000", "ADD 1 5 switch", "LED - high", "BUTTON 9"], ["OK"] * 5, "OK"),
    (["ADD 9 1 switch"], ["OK"], "duplicate"),
    (["ADD 9 1 servo 50"], ["OK"], "pulses"),
    (["CRSF 2"], ["OK"], "duplicate"),
    (["CLEAR", "ADD 11 1 servo 50"], ["OK", "OK"], "unusable"),
    (["CLEAR", "LED 20 low"], ["OK", "OK"], "unusable"),
    (["ADD 0 7 switch"], ["OK"], "OK"),
    (["ADD 0 7 servo 50"], ["OK"], "pulses"),
    (["CLEAR", "ADD 0 1 servo 50", "ADD 1 1 servo 100", "ADD 2 1 pwm 1000", "ADD 3 1 pwm 2000",
      "ADD 4 1 pwm 3000"], ["OK"] * 6, "rates"),
    (["CLEAR"] + [f"ADD {g} 1 switch" for g in range(9)], ["OK"] * 9 + ["ERR full"], "OK"),
    (["CLEAR"] + [f"ADD {g} 1 switch" for g in range(8)] + ["ADD 9 1 servo"], ["OK"] * 9 + ["ERR args"], "OK"),
    (["ADD 0 0 servo 50", "ADD 0 13 servo 50", "ADD 0 1 servo 49", "ADD 0 1 servo 401",
      "ADD 0 1 pwm 9", "ADD 0 1 pwm 40001", "ADD 0 1 pwm 100000", "ADD 0 1 switch 50", "ADD - 1 switch",
      "ADD 01 1 switch", "ADD 100 1 switch", "ADD 0 1 dimmer 50", "ADD 0 1", "ADD"], ["ERR args"] * 14, "OK"),
    (["", " CLEAR", "CLEAR ", "ADD  0 1 switch", "CLEAR now", "clear", "LED 8", "LED 8 dim",
      "LED 8 low on", "CRSF", "CRSF 1 2", "BUTTON -1", "WHAT"], ["ERR args"] * 13, "OK"),
    (["CRSF -", "BUTTON -", "LED 0 high"], ["OK"] * 3, "OK"),
]


def compile_pins():
    BUILD.mkdir(parents=True, exist_ok=True)
    config = (SOURCES / "pin_config.h").read_text()
    (BUILD / "pin_config_under_test.h").write_text(re.sub(BOARD_ONLY, "", config))
    program = BUILD / "pins"
    subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", f"-I{SOURCES}",
                    f"-I{BUILD}", str(TESTS / "pins.c"), str(SOURCES / "pin_map.c"),
                    str(SOURCES / "output_signal.c"), "-o", str(program)], check=True)
    return program


def run(command, lines=()):
    text = "".join(line + "\n" for line in lines)
    return subprocess.run(command, input=text, check=True, capture_output=True, text=True,
                          timeout=30).stdout.splitlines()


def half_up(numerator, denominator):
    return (numerator + denominator // 2) // denominator


class PinMapTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pins = compile_pins()

    def board(self, lines):
        return run([str(self.pins), "map"], lines)

    def test_each_line_and_the_check(self):
        for lines, replies, check in CASES:
            with self.subTest(lines=lines):
                output = self.board(lines)
                self.assertEqual(output[:len(lines)], replies)
                self.assertEqual(output[len(lines)], f"CHECK {check}")

    def test_the_listing_rebuilds_the_same_map(self):
        for lines, _, _ in CASES:
            with self.subTest(lines=lines):
                listing = [line[5:] for line in self.board(lines) if line.startswith("LIST ")]
                again = self.board(listing)
                self.assertEqual(again[:len(listing)], ["OK"] * len(listing))
                self.assertEqual([line[5:] for line in again if line.startswith("LIST ")], listing)

    def test_the_defaults(self):
        listing = [line for line in self.board([]) if line.startswith("LIST ")]
        self.assertEqual(listing, ["LIST CLEAR"] + [f"LIST ADD {c + 1} {c} servo 50" for c in range(1, 7)] +
                         ["LIST CRSF 10", "LIST LED 8 low", "LIST BUTTON 9"])

    @unittest.skipUnless(NODE, "Node.js is not installed")
    def test_the_web_page_agrees_with_the_board(self):
        cli = str(ROOT / "tests" / "web" / "pin_map_cli.js")
        for lines, _, _ in CASES:
            with self.subTest(lines=lines):
                self.assertEqual(run([NODE, cli], lines), self.board(lines))


class OutputSignalTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.output = run([str(compile_pins()), "signal"])

    def test_servo_pulses_last_the_channel_value(self):
        values = [988, 988, 1500, 2012, 2012]  # 900 and 2100 are out of range and clamp
        for line, hz in zip(self.output[:2], (50, 400)):
            words = line.split()
            self.assertEqual(words[:4], ["servo", str(hz), "bits", "14"])
            self.assertEqual(list(map(int, words[4:])), [half_up(v * hz << 14, 1_000_000) for v in values])

    def test_pwm_goes_from_zero_to_full(self):
        for line, hz, bits in zip(self.output[2:4], (1000, 40000), (14, 9)):
            words = line.split()
            self.assertEqual(words[:4], ["pwm", str(hz), "bits", str(bits)])
            full = 1 << bits
            self.assertEqual(list(map(int, words[4:])), [0, 0, half_up(512 * full, 1024), full, full])

    def test_switches_and_failsafe(self):
        self.assertEqual(self.output[4], "switch 0 1 1")
        self.assertEqual(self.output[5], "failsafe 1500 988 1500")


class PinCommandTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pins = compile_pins()

    def commands(self, lines):
        return run([str(self.pins), "commands"], lines)

    def test_save_list_and_apply_after_a_restart(self):
        output = self.commands([
            "PINS?",
            "PINS ADD 9 1 switch", "PINS SAVE",
            "PINS CLEAR", "PINS ADD 0 3 pwm 20000", "PINS ADD 1 5 switch", "PINS LED 8 high",
            "PINS BUTTON 9", "PINS SAVE",
            "PINS?",
            "PINS FOO", "PINS",
        ])
        defaults = ["PINS CLEAR"] + [f"PINS ADD {c + 1} {c} servo 50" for c in range(1, 7)] + \
                   ["PINS CRSF 10", "PINS LED 8 low", "PINS BUTTON 9", "PINS END"]
        saved = ["PINS CLEAR", "PINS ADD 0 3 pwm 20000", "PINS ADD 1 5 switch", "PINS CRSF -",
                 "PINS LED 8 high", "PINS BUTTON 9", "PINS END"]
        self.assertEqual(output, defaults + ["OK", "ERR duplicate"] + ["OK"] * 6 + saved +
                         ["ERR args", "NOT MINE", "ACTIVE 6 outputs, LED 8"])

    def test_listing_discards_an_unsaved_draft(self):
        output = self.commands(["PINS CLEAR", "PINS?", "PINS SAVE", "PINS?"])
        self.assertEqual(output.count("PINS ADD 2 1 servo 50"), 2)
        self.assertEqual(output[-2:], ["PINS END", "ACTIVE 6 outputs, LED 8"])

    def test_restart(self):
        self.assertEqual(self.commands(["RESTART"]), ["OK", "RESTARTED"])


if __name__ == "__main__":
    unittest.main()
