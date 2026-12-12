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

"""Reject stale or altered offline browser bundles without requiring Node in IDF."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--image", type=Path, help="Also verify assets in the compiled C5 application binary")
args = parser.parse_args()
manifest = json.loads((ROOT / "bundle/manifest.json").read_text())
expected = {"src/" + file.name for file in (ROOT / "src").iterdir() if file.is_file()}
expected.update({"package.json", "package-lock.json", "build.mjs"})
if set(manifest["sources"]) != expected:
    raise SystemExit("Companion source inventory changed. Run node build.mjs in companion_web.")
outputs = {"companion.html.gz", "companion.css.gz", "companion.js.gz"}
if set(manifest["outputs"]) != outputs:
    raise SystemExit("Invalid Companion bundle inventory")
for group, directory in (("sources", ROOT), ("outputs", ROOT / "bundle")):
    for name, expected_hash in manifest[group].items():
        data = (directory / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected_hash:
            raise SystemExit(f"Stale Companion bundle: {name}. Run node build.mjs in companion_web.")
        if group == "outputs" and len(data) > 256 * 1024:
            raise SystemExit(f"Companion asset exceeds its flash budget: {name}")
print("Companion browser source and bundle hashes verified.")
if args.image is not None:
    image = args.image.read_bytes()
    for name in sorted(outputs):
        asset = (ROOT / "bundle" / name).read_bytes()
        occurrences = image.count(asset)
        if occurrences != 1:
            raise SystemExit(
                f"Compiled Companion asset mismatch: {name} occurs {occurrences} times "
                f"in {args.image}. Rebuild C5 after regenerating the bundle."
            )
    print(f"Compiled Companion assets verified: {args.image}")
    print(f"Image SHA-256: {hashlib.sha256(image).hexdigest()}")
    print("This verifies embedded bytes only, not device installation or HTTP operation.")
