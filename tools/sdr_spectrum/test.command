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
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
source "$ROOT/tools/highboy/test_workspace.sh"
test_workspace_enter "$0" "$@"
TMP_SDR="$(mktemp -d "$TMPDIR/highboy-sdr.XXXXXX")"
trap 'rm -rf "$TMP_SDR"' EXIT
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$ROOT/firmware_p4/components/Service/sdr_spectrum/include" "$ROOT/tools/sdr_spectrum/test_fft.c" "$ROOT/firmware_p4/components/Service/sdr_spectrum/sdr_fft.c" -lm -o "$TMP_SDR/fft"
"$TMP_SDR/fft"
if [[ -f "$ROOT/tools/app_sdk/rtlsdr/app.c" ]]; then
  cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$ROOT/firmware_p4/components/Service/app_runtime/include" "$ROOT/tools/sdr_spectrum/test_render.c" "$ROOT/tools/app_sdk/rtlsdr/rtl_device.c" "$ROOT/tools/app_sdk/rtlsdr/rtl_fft.c" "$ROOT/tools/app_sdk/rtlsdr/protocol/tuner_fc0013.c" -o "$TMP_SDR/render"
  "$TMP_SDR/render"
fi
python3 "$ROOT/tools/sdr_spectrum/test_lifecycle.py"

python3 "$ROOT/tools/sdr_spectrum/test_factory_pid.py"

python3 "$ROOT/tools/sdr_spectrum/test_shutdown.py"
