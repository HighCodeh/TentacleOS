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

"""Exercise the bundle verifier against complete, missing and duplicated assets."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WEB = ROOT / "firmware_c5/components/Applications/companion_web"


class WebImageTest(unittest.TestCase):
    def check_image(self, data, expected_status):
        with tempfile.TemporaryDirectory(prefix="highboy-web-image-") as directory:
            image = Path(directory) / "application.bin"
            image.write_bytes(data)
            result = subprocess.run(
                [sys.executable, str(WEB / "verify_bundle.py"), "--image", str(image)],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(result.returncode, expected_status, result.stdout + result.stderr)
            return result.stdout + result.stderr

    def test_embedded_assets(self):
        assets = [(WEB / "bundle" / name).read_bytes() for name in
                  ("companion.html.gz", "companion.css.gz", "companion.js.gz")]
        image = b"synthetic application prefix" + b"".join(assets) + b"suffix"
        self.assertIn("embedded bytes only", self.check_image(image, 0))
        for asset in assets:
            with self.subTest(case="missing", size=len(asset)):
                self.assertIn("occurs 0 times", self.check_image(image.replace(asset, b""), 1))
            with self.subTest(case="duplicate", size=len(asset)):
                self.assertIn("occurs 2 times", self.check_image(image + asset, 1))
            with self.subTest(case="corrupt", size=len(asset)):
                changed = bytearray(asset)
                changed[len(changed) // 2] ^= 1
                self.assertIn("occurs 0 times", self.check_image(image.replace(asset, changed), 1))


if __name__ == "__main__":
    unittest.main()
