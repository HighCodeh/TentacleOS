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
source "$repo/tools/highboy/test_workspace.sh"
test_workspace_enter "$0" "$@"
source "$repo/tools/highboy/test_colors.sh"
source "$repo/tools/highboy/test_environment.sh"
python3 "$repo/tools/highboy/test_dependencies.py"
failures=0
failed_suites=()
suite_results=()
suite_log_dir="$(mktemp -d /tmp/highboy-test-logs.XXXXXX)"
printf 'Test logs: %s\n' "$suite_log_dir"
run_suite() {
  local name="$1"
  shift
  local log="$suite_log_dir/$name.log"
  test_print info '\nRunning %s tests...\n' "$name"
  if env -u FORCE_COLOR NO_COLOR=1 PYTHON_COLORS=0 "$@" 2>&1 | tee "$log" | python3 -u "$repo/tools/highboy/test_output.py"; then
    suite_results+=("PASS: $name")
  else
    local statuses=("${PIPESTATUS[@]}")
    test_print fail 'FAILED suite: %s (test exit=%s, log exit=%s, display exit=%s)\n' "$name" "${statuses[0]}" "${statuses[1]}" "${statuses[2]}" >&2
    suite_results+=("FAIL: $name (test exit=${statuses[0]}, log exit=${statuses[1]}, display exit=${statuses[2]})")
    failed_suites+=("$name")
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
  suite_results+=("FAIL: SDMMC (SDK path missing)")
else
  run_suite SDMMC python3 "$repo/tools/sdmmc/test_sdmmc.py" --idf "$sdk"
fi
test_print info '\nOffline test summary:\n'
for result in "${suite_results[@]}"; do
  case "$result" in
    PASS:*) test_print pass '  %s\n' "$result" ;;
    *) test_print fail '  %s\n' "$result" ;;
  esac
done
printf 'Full logs: %s\n' "$suite_log_dir"
if [ "$failures" -ne 0 ]; then
  for name in "${failed_suites[@]}"; do
    printf '\nFailed groups in %s (see %s/%s.log):\n' "$name" "$suite_log_dir" "$name" >&2
    grep -E '^FAILED (host test group|UI test):' "$suite_log_dir/$name.log" >&2 || true
  done
  test_print fail '%s test suite(s) failed; build blocked.\n' "$failures" >&2
  exit 1
fi
test_print pass 'All registered offline test suites passed.\n'
