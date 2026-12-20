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

if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != "--tests" ]; }; then
  echo "Usage: ./tools/setup.sh [--tests]" >&2
  exit 2
fi
echo "Setting up TentacleOS development environment..."
if ! command -v python3 >/dev/null 2>&1; then
  echo "Python 3 with venv/pip support is required. Install Python 3 and rerun ./tools/setup.sh." >&2
  exit 1
fi
python3 "$REPO_ROOT/tools/highboy/formatter.py" --install
git -C "$REPO_ROOT" config core.hooksPath .githooks
echo "Git hooks path set to .githooks/"
if [ "${1:-}" = "--tests" ]; then
  test_git_dir="$(git -C "$REPO_ROOT" rev-parse --path-format=absolute --git-common-dir)"
  test_venv="$test_git_dir/highboy-tools/tests"
  python3 -m venv "$test_venv"
  "$test_venv/bin/python" -m pip install \
    -r "$REPO_ROOT/tools/host_link/requirements.txt" \
    -r "$REPO_ROOT/tools/dependencies/requirements.txt" \
    -r "$REPO_ROOT/tools/highboy/tests/requirements-ui.txt" pypng lz4 numpy
  printf 'Test environment ready: %s (selected automatically by --test)\n' "$test_venv"
  source "$REPO_ROOT/tools/highboy/test_environment.sh"
  "$test_venv/bin/python" "$REPO_ROOT/tools/highboy/test_dependencies.py"
fi
echo "Setup complete!"
