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

"""Resolve the pinned formatter without depending on an interactive shell PATH."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import venv

VERSION = "22.1.5"
ROOT = Path(__file__).resolve().parents[2]


def environment_path():
    common = subprocess.check_output(
        ["git", "-C", str(ROOT), "rev-parse", "--git-common-dir"], text=True).strip()
    return (ROOT / common).resolve() / "highboy-tools" / "formatter"


def version_of(executable):
    try:
        result = subprocess.run([str(executable), "--version"], text=True,
                                capture_output=True, check=True, timeout=10)
    except (OSError, subprocess.SubprocessError):
        return None
    match = re.search(r"\bversion\s+(\d+\.\d+\.\d+)\b", result.stdout)
    return match.group(1) if match else None


def resolve_formatter():
    local = environment_path() / "bin" / "clang-format"
    for candidate in (local, shutil.which("clang-format")):
        if candidate and version_of(candidate) == VERSION:
            return str(candidate)
    raise SystemExit(f"clang-format {VERSION} is required. Run ./tools/setup.sh "
                     "to install the pinned formatter and configure Git hooks.")


def install_formatter():
    environment = environment_path()
    executable = environment / "bin" / "clang-format"
    if version_of(executable) != VERSION:
        print(f"Installing clang-format {VERSION} in {environment}", flush=True)
        try:
            venv.EnvBuilder(with_pip=True).create(environment)
            subprocess.run([str(environment / "bin" / "python"), "-m", "pip",
                            "--disable-pip-version-check", "install",
                            f"clang-format=={VERSION}"], check=True)
        except (OSError, subprocess.SubprocessError) as error:
            raise SystemExit("Formatter installation failed. Check Python venv/pip support "
                             "and network access, then rerun ./tools/setup.sh. "
                             f"Details: {error}") from None
    if version_of(executable) != VERSION:
        raise SystemExit(f"Installed formatter failed validation; expected {VERSION}. "
                         "Rerun ./tools/setup.sh after checking the installation output.")
    print(f"Formatter ready: clang-format {VERSION}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", action="store_true")
    args = parser.parse_args()
    if args.install:
        install_formatter()
    else:
        print(resolve_formatter())


if __name__ == "__main__":
    main()
