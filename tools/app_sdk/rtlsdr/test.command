#!/usr/bin/env bash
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
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../../.."
source "$ROOT/tools/highboy/test_workspace.sh"
test_workspace_enter "$0" "$@"
TEST_DIR="$(mktemp -d "$TMPDIR/highboy-rtlsdr.XXXXXX")"
trap 'rm -rf "$TEST_DIR"' EXIT
for TEST in test_device test_app; do
  cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$ROOT/firmware_p4/components/Service/app_runtime/include" "$HERE/$TEST.c" "$HERE/rtl_device.c" "$HERE/rtl_fft.c" "$HERE/protocol/tuner_fc0013.c" -o "$TEST_DIR/$TEST"
  "$TEST_DIR/$TEST"
done
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -Dsdr_fft_compute=rtl_fft_compute -I"$ROOT/firmware_p4/components/Service/sdr_spectrum/include" "$ROOT/tools/sdr_spectrum/test_fft.c" "$HERE/rtl_fft.c" -lm -o "$TEST_DIR/fft"
"$TEST_DIR/fft"
