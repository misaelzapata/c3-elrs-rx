"""Runs the standalone receiver's C code on this computer, against a simulated radio."""
import re
import subprocess
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES, TESTS, BUILD = ROOT / "firmware" / "src", ROOT / "tests" / "firmware", ROOT / "build" / "firmware"
PORTABLE = [SOURCES / name for name in ("channel_filter.c", "lora_track.c", "elrs_link.c", "elrs_identify.c")]
BOARD_ONLY = (r'#include "(elrs_uid|pin_config|pair_button|channel_output|crsf_output|status_led|esp_system|'
              r'esp_heap_caps|hal/wdt_hal|soc/rtc)\.h"\n')
PACKETS = 40
SEEDS = range(1, 7)
LOCKS = 2  # at the start, and after the three seconds without signal


def compile_program(name):
    program = BUILD / name
    subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Wno-unused-function", f"-I{SOURCES}", f"-I{BUILD}",
                    str(TESTS / f"{name}.c"), *map(str, PORTABLE), "-lm", "-o", str(program)], check=True)
    return program


def run(program, *arguments):
    return subprocess.run([str(program), *map(str, arguments)], check=True, capture_output=True, text=True,
                          timeout=60).stdout


class FirmwareTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        BUILD.mkdir(parents=True, exist_ok=True)
        receiver = (SOURCES / "elrs_receiver.h").read_text()
        (BUILD / "receiver_under_test.h").write_text(re.sub(BOARD_ONLY, "", receiver))
        cls.decoder, cls.simulation = compile_program("decoder"), compile_program("simulation")

    def test_decodes_packets_in_noise(self):
        for noise in (1, 10, 35):  # the signal has an amplitude of 25
            received, found, wrong = map(int, run(self.decoder, noise).split())
            self.assertEqual((received, wrong), (PACKETS, 0), f"noise {noise}")
            self.assertGreaterEqual(found, PACKETS - 1, f"noise {noise}")

    def simulate(self, loss, ghost, paired=1):
        with ThreadPoolExecutor(6) as pool:
            for seed, output in zip(SEEDS, pool.map(lambda seed: run(self.simulation, seed, loss, ghost, paired), SEEDS)):
                outputs, _, wrong, learned = output.splitlines()[-1].split()[1:]
                yield seed, output.count("LOCK"), int(outputs), int(wrong), learned == "1"

    def test_follows_a_strong_radio_without_losing_it(self):
        for seed, locks, outputs, wrong, _ in self.simulate(loss=0, ghost=0.3):
            self.assertEqual((locks, wrong), (LOCKS, 0), f"seed {seed}")
            self.assertGreater(outputs, 300, f"seed {seed}")

    def test_never_outputs_a_wrong_value_when_packets_are_lost(self):
        for seed, _, _, wrong, _ in self.simulate(loss=0.3, ghost=0.3):
            self.assertEqual(wrong, 0, f"seed {seed}")

    def test_the_button_pairs_with_another_radio(self):
        for loss in (0, 0.2):
            for seed, _, outputs, wrong, learned in self.simulate(loss, ghost=0.3, paired=0):
                self.assertTrue(learned, f"loss {loss} seed {seed}")
                self.assertEqual(wrong, 0, f"loss {loss} seed {seed}")
                self.assertGreater(outputs, 300, f"loss {loss} seed {seed}")


if __name__ == "__main__":
    unittest.main()
