#!/bin/bash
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

set -euo pipefail

REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

echo "Setting up TentacleOS development environment..."
if ! command -v python3 >/dev/null 2>&1; then
  echo "Python 3 with venv/pip support is required. Install Python 3 and rerun ./tools/setup.sh." >&2
  exit 1
fi
python3 "$REPO_ROOT/tools/highboy/formatter.py" --install
git -C "$REPO_ROOT" config core.hooksPath .githooks
echo "Git hooks path set to .githooks/"
echo "Setup complete!"
