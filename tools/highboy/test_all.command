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

# All registered offline suites; never use hardware acceptance scripts here.
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
failures=0
run_suite() {
  local name="$1"
  shift
  printf '\nRunning %s tests...\n' "$name"
  if ! "$@"; then
    printf 'FAILED suite: %s\n' "$name" >&2
    failures=$((failures + 1))
  fi
}
run_suite Host bash "$repo/tools/highboy/test.command"
run_suite UI bash "$repo/tools/highboy/test_ui.command"
run_suite WebUI node --test "$repo"/firmware_c5/components/Applications/companion_web/tests/*.test.mjs
sdk="${HIGHBOY_P4_IDF_PATH:-${IDF_PATH:-}}"
if [ -z "$sdk" ]; then
  echo 'SDMMC tests require HIGHBOY_P4_IDF_PATH or IDF_PATH (ESP-IDF v6.1).' >&2
  failures=$((failures + 1))
else
  run_suite SDMMC python3 "$repo/tools/sdmmc/test_sdmmc.py" --idf "$sdk"
fi
if [ "$failures" -ne 0 ]; then
  printf '%s test suite(s) failed; build blocked.\n' "$failures" >&2
  exit 1
fi
echo 'All registered offline test suites passed.'
