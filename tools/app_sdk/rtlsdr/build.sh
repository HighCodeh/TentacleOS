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
SDK="$HERE/.."
ROOT="$SDK/../.."
BUILD="$HERE/build"
mkdir -p "$BUILD"
for SOURCE in app.c rtl_device.c rtl_fft.c protocol/tuner_fc0013.c; do
  OBJECT="${SOURCE##*/}"
  riscv32-esp-elf-gcc -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -Os -ffreestanding -fno-common -mno-relax -ffunction-sections -fdata-sections -Wall -Wextra -Werror -I"$ROOT/firmware_p4/components/Service/app_runtime/include" -I"$HERE" -c "$HERE/$SOURCE" -o "$BUILD/$OBJECT.o"
done
riscv32-esp-elf-gcc -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -nostdlib -Wl,-r -Wl,--no-relax "$BUILD/app.c.o" "$BUILD/rtl_device.c.o" "$BUILD/rtl_fft.c.o" "$BUILD/tuner_fc0013.c.o" -o "$HERE/app.elf"
if [ -n "$(riscv32-esp-elf-nm -u "$HERE/app.elf")" ]; then
  echo "Unexpected unresolved app imports" >&2
  exit 1
fi
"${SYSTEM_PYTHON:-/usr/bin/python3}" "$SDK/hb_pack.py" "$HERE/app.elf" "$HERE/RTLSDR.hb" --name RTLSDR --caps 0x220 --sign "${TOS_APP_SIGNING_KEY:-$SDK/keys/dev_ed25519.key}" --abi-major 1 --abi-minor 27
sed -n '2,15s/^# *//p' "$0" > "$HERE/RTLSDR.hb.license"
cp "$HERE/RTLSDR.hb.license" "$HERE/app.elf.license"
