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

"""Fail early on missing offline-test dependencies; never install implicitly."""
import importlib
import shutil
import subprocess
import sys

MODULES = {"serial": "pyserial", "cryptography": "cryptography", "PIL": "Pillow",
           "png": "pypng", "lz4.block": "lz4", "numpy": "numpy",
           "idf_component_manager": "idf-component-manager", "fido2": "fido2"}


def main():
    missing = []
    print(f"Test Python: {sys.executable}", flush=True)
    for module, package in MODULES.items():
        try:
            importlib.import_module(module)
        except (ImportError, OSError) as error:
            missing.append(f"Python {package}: {error}")
    for command in ("node", "cc", "cmake", "pkg-config"):
        if not shutil.which(command):
            missing.append(f"Executable: {command}")
    if shutil.which("pkg-config"):
        for package in ("libsodium", "openssl"):
            result = subprocess.run(["pkg-config", "--exists", package], capture_output=True)
            if result.returncode:
                missing.append(f"Native library: {package} (pkg-config)")
    if missing:
        print("Test dependencies missing; tests and compilation were not started:", file=sys.stderr)
        for item in missing:
            print(f"  - {item}", file=sys.stderr)
        print("Run ./tools/setup.sh --tests; --test selects the prepared environment automatically.", file=sys.stderr)
        print("macOS: brew install libsodium openssl@3 pkg-config cmake node", file=sys.stderr)
        print("Debian/Ubuntu: install libsodium-dev libssl-dev pkg-config cmake nodejs build-essential", file=sys.stderr)
        return 1
    print("Test dependencies available.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
