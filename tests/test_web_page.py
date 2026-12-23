"""The pin page in a headless Chrome, against a simulated board (tests/web/fake_board.js)."""
import functools
import html
import json
import os
import re
import shutil
import subprocess
import tempfile
import threading
import unittest
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB, CHECKS = ROOT / "web", ROOT / "tests" / "web"
CHROMES = [os.environ.get("CHROME", ""), "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
           "google-chrome", "chromium", "chromium-browser"]
CHROME = next((path for path in map(shutil.which, filter(None, CHROMES)) if path), None)


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def check_page(folder):
    page = (WEB / "index.html").read_text()
    page = page.replace('<script src="pin_map.js"></script>',
                        '<script src="pin_map.js"></script>\n  <script src="fake_board.js"></script>')
    page = page.replace("</body>", '<pre id="result"></pre>\n<script src="page_check.js"></script>\n</body>')
    for source in [*WEB.iterdir(), CHECKS / "fake_board.js", CHECKS / "page_check.js"]:
        shutil.copy(source, folder)
    (folder / "check.html").write_text(page)


@unittest.skipUnless(CHROME, "Chrome is not installed")
class WebPageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as folder:
            check_page(Path(folder))
            handler = functools.partial(QuietHandler, directory=folder)
            with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
                threading.Thread(target=server.serve_forever, daemon=True).start()
                url = f"http://127.0.0.1:{server.server_address[1]}/check.html"
                dom = subprocess.run([CHROME, "--headless=new", "--disable-gpu", "--no-first-run",
                                      f"--user-data-dir={folder}/profile", "--virtual-time-budget=10000",
                                      "--dump-dom", url], capture_output=True, text=True, timeout=60).stdout
                server.shutdown()
        found = re.search(r'<pre id="result">(.*?)</pre>', dom, re.S)
        cls.result = json.loads(html.unescape(found.group(1))) if found and found.group(1) else None

    def setUp(self):
        self.assertIsNotNone(self.result, "the page did not finish")
        self.steps = self.result["steps"]

    def test_no_script_errors(self):
        self.assertEqual(self.result["errors"], [])

    def test_the_form_shows_what_the_board_would_refuse(self):
        self.assertEqual(self.steps["start"]["rows"], 6)
        self.assertEqual(self.steps["start"]["problem"], "")
        self.assertEqual(self.steps["sevenServos"]["problem"], "At most 6 servo and PWM outputs.")
        self.assertEqual(self.steps["sixServosAndASwitch"]["problem"], "")
        self.assertEqual(self.steps["crsfOnAServoPin"]["problem"], "Two functions use the same pin.")
        self.assertIn("50 to 400 Hz", self.steps["servoTooFast"]["problem"])
        self.assertIn("4 different frequencies", self.steps["fiveRates"]["problem"])
        self.assertEqual(self.steps["defaults"]["problem"], "")
        self.assertFalse(self.steps["start"]["save"], "saving needs a board")

    def test_save_sends_the_lines_then_restarts_the_board(self):
        self.assertTrue(self.steps["connected"]["save"])
        self.assertEqual(self.result["sent"], [
            "PINS?", "PINS CLEAR", "PINS ADD 2 1 pwm 1000", "PINS ADD 3 2 servo 50", "PINS ADD 4 3 servo 50",
            "PINS ADD 5 4 servo 50", "PINS ADD 6 5 servo 50", "PINS ADD 7 6 servo 50", "PINS CRSF -",
            "PINS LED 8 high", "PINS BUTTON 9", "PINS SAVE", "RESTART"])
        self.assertEqual(self.result["stored"][1], "ADD 2 1 pwm 1000")
        self.assertIn("restarting", self.steps["saved"]["status"])
        self.assertEqual(self.steps["saved"]["connect"], "Connect")

    def test_reconnecting_reads_what_was_saved(self):
        self.assertEqual(self.result["firstRow"], ["2", "1", "pwm", "1000"])
        self.assertEqual(self.steps["disconnected"]["status"], "Not connected.")
        self.assertEqual(self.result["closed"], 2)


if __name__ == "__main__":
    unittest.main()
