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

"""Fail when a simulator snapshot is a single colour."""
import sys

pixels = open(sys.argv[1], "rb").read().split(b"\n", 3)[3]
colours = {pixels[i:i + 3] for i in range(0, len(pixels), 3)}
sys.exit(0 if len(colours) > 1 else "HLE snapshot is a single colour")
