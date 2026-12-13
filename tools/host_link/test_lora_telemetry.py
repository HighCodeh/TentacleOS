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

"""Exercise production telemetry encoding and ownership without RF hardware."""
from pathlib import Path
import re
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
source = (root / 'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
defines = '\n'.join(re.findall(r'^#define LORA_TELEMETRY_.*$', source, re.M))
body = source[source.index('static uint8_t handle_telemetry('):source.index('uint8_t host_lora_handle(')]
fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_OK 0
#define ESP_OK 0
static atomic_bool s_owns_radio, s_chat_active;
static bool running;
static int rssi_error, stats_error, calls;
typedef struct {uint16_t nb_pkt_received,nb_crc_error,nb_header_error;} sx1262_stats_t;
static bool sx1262_is_running(void){return running;}
static int sx1262_get_rssi_inst(int16_t *out){calls++;*out=-103;return rssi_error;}
static int sx1262_get_stats(sx1262_stats_t *out){calls++;*out=(sx1262_stats_t){65535,0,9};return stats_error;}
"""
checks = r"""
int main(void){
 uint8_t out[12];uint16_t length=0;memset(out,0xAA,sizeof(out));
 assert(handle_telemetry(1,out,10,&length)==1&&calls==0);
 assert(handle_telemetry(0,out,9,&length)==1&&calls==0);
 assert(handle_telemetry(0,out,10,&length)==0&&length==10&&out[0]==1&&!out[1]&&calls==0);
 s_owns_radio=true;s_chat_active=true;running=true;
 assert(handle_telemetry(0,out,10,&length)==0&&out[1]==7&&calls==2);
 assert(out[2]==153&&out[3]==255&&out[4]==255&&out[5]==255&&out[6]==0&&out[8]==9&&out[10]==0xAA);
 rssi_error=1;handle_telemetry(0,out,10,&length);assert(out[1]==5&&out[2]==0&&out[3]==0);
 stats_error=1;handle_telemetry(0,out,10,&length);assert(out[1]==1&&out[4]==0&&out[8]==0);
 s_owns_radio=false;int before=calls;handle_telemetry(0,out,10,&length);assert(out[1]==0&&calls==before);
 s_owns_radio=true;s_chat_active=false;handle_telemetry(0,out,10,&length);assert(out[1]==0&&calls==before);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path/'test.c').write_text(source.split('#include')[0]+fixture+defines+'\n'+body+checks)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('LoRa telemetry ownership, bounds and partial-read checks passed.')
