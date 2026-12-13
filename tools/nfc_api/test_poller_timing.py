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


"""Check coherent production timing snapshots and measured-FDT reads."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/nfc/protocols/iso14443a/nfc_poller.c').read_text()
code="\n".join(extract(source,name) for name in ['void nfc_poller_set_timing(', 'nfc_poller_timing_t nfc_poller_get_timing(', 'uint32_t nfc_poller_get_last_fdt_us('])
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
typedef struct {uint32_t guard_time_us,fdt_min_us;bool validate_fdt;} nfc_poller_timing_t;
static uint32_t s_guard_time_us,s_fdt_min_us,s_last_fdt_us;
static bool s_validate_fdt,locked;
static int s_timing_lock;
#define portENTER_CRITICAL(p) do{(void)(p);assert(!locked);locked=true;}while(0)
#define portEXIT_CRITICAL(p) do{(void)(p);assert(locked);locked=false;}while(0)
"""
test=r"""
int main(void){
 nfc_poller_timing_t timing=nfc_poller_get_timing();assert(!timing.guard_time_us&&!timing.validate_fdt);
 nfc_poller_set_timing(5000,123,true);timing=nfc_poller_get_timing();
 assert(timing.guard_time_us==5000&&timing.fdt_min_us==123&&timing.validate_fdt&&!locked);
 nfc_poller_set_timing(0,0,false);timing=nfc_poller_get_timing();assert(!timing.guard_time_us&&!timing.fdt_min_us&&!timing.validate_fdt);
 s_last_fdt_us=456;assert(nfc_poller_get_last_fdt_us()==456&&!locked);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(source.split('#include')[0]+fixture+code+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('NFC timing snapshots and lock balance passed')
