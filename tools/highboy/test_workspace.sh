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

# Source from a test runner after resolving its repository directory.
test_workspace_enter() {
  local test_runner="$1"
  shift
  case "${HIGHBOY_TEST_WORKSPACE:-}" in
    /tmp/highboy-tests.*|/tmp/highboy-ui.*)
      if [ "$(dirname "$HIGHBOY_TEST_WORKSPACE")" = /tmp ] &&
         [ -d "$HIGHBOY_TEST_WORKSPACE" ] && [ ! -L "$HIGHBOY_TEST_WORKSPACE" ] &&
         [ "${TMPDIR:-}" = "$HIGHBOY_TEST_WORKSPACE" ] &&
         [ "${TMP:-}" = "$HIGHBOY_TEST_WORKSPACE" ] &&
         [ "${TEMP:-}" = "$HIGHBOY_TEST_WORKSPACE" ]; then
        return
      fi ;;
  esac
  local test_manager
  test_manager="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/test_workspace.py"
  exec python3 "$test_manager" -- bash "$test_runner" "$@"
}
