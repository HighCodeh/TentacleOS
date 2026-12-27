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

"""Color live test status lines after the plain log writer."""
import os
import sys


def color_for(line):
    text = line.lstrip()
    if text.startswith(("FAIL:", "FAILED", "ERROR:", "✖", "not ok ")):
        return "31"
    if text.startswith(("PASS:", "PASS ", "✔", "ok ")) or text.strip() == "OK":
        return "32"
    if text.startswith(("RUN:", "Running ", "ℹ")):
        return "36"
    if text.startswith(("warning:", "WARNING:", "SKIP", "skipped")):
        return "33"
    return ""


def main():
    use_color = sys.stdout.isatty() and os.environ.get("TERM", "dumb") != "dumb" and not os.environ.get("NO_COLOR")
    for line in sys.stdin:
        color = color_for(line) if use_color else ""
        sys.stdout.write(f"\033[{color}m{line}\033[0m" if color else line)
        sys.stdout.flush()


if __name__ == "__main__":
    main()
