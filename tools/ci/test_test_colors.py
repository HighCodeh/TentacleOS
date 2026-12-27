#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Terminal-only colors must not alter logs or command failure propagation."""
import os
from pathlib import Path
import pty
import select
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "tools/highboy/test_output.py"
COLORS = ROOT / "tools/highboy/test_colors.sh"
SAMPLE = "RUN: fixture\nPASS: fixture\nFAILED fixture\nWARNING: fixture\nError: expected negative case\n"


def terminal_run(command, environment, input_text=""):
    master, slave = pty.openpty()
    try:
        child = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=slave,
                                 stderr=subprocess.PIPE, env=environment, text=True)
        _, errors = child.communicate(input_text, timeout=10)
        data = b""
        while select.select([master], [], [], 0.05)[0]:
            data += os.read(master, 4096)
        return child.returncode, data.decode().replace("\r\n", "\n"), errors
    finally:
        os.close(master)
        os.close(slave)


class ColorTests(unittest.TestCase):
    def test_live_colors_and_plain_log(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "suite.log"
            command = ["bash", "-o", "pipefail", "-c", 'tee "$1" | "$2" -u "$3"',
                       "test", str(log), sys.executable, str(OUTPUT)]
            env = {**os.environ, "TERM": "xterm-256color", "NO_COLOR": ""}
            status, output, errors = terminal_run(command, env, SAMPLE)
            self.assertEqual(status, 0, errors)
            for code in ("31", "32", "33", "36"):
                self.assertIn(f"\033[{code}m", output)
            self.assertEqual(log.read_text(), SAMPLE)
            self.assertNotIn("\033[31mError: expected", output)

    def test_disabled_and_redirected_output(self):
        for term, no_color in (("dumb", ""), ("xterm", "1")):
            status, output, errors = terminal_run([sys.executable, str(OUTPUT)],
                {**os.environ, "TERM": term, "NO_COLOR": no_color}, SAMPLE)
            self.assertEqual(status, 0, errors)
            self.assertEqual(output, SAMPLE)
        result = subprocess.run([sys.executable, str(OUTPUT)], input=SAMPLE,
                                text=True, capture_output=True, check=True,
                                env={**os.environ, "TERM": "xterm", "NO_COLOR": ""})
        self.assertEqual(result.stdout, SAMPLE)

    def test_summary_colors(self):
        command = ["bash", "-c", 'source "$1"; test_print pass "%s\n" "PASS: summary"', "test", str(COLORS)]
        for no_color in ("", "1"):
            status, output, errors = terminal_run(command,
                {**os.environ, "TERM": "xterm", "NO_COLOR": no_color})
            self.assertEqual(status, 0, errors)
            self.assertEqual("\033[32m" in output, not bool(no_color))


if __name__ == "__main__":
    unittest.main()
