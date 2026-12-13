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

"""Check device telemetry snapshots and unchanged version framing."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_state.c").read_text()
function = source[source.index("static uint8_t do_device_state("):source.index("static uint8_t do_console_exec(")]
defines = "\n".join(re.findall(r"^#define STATE_(?:BATTERY_\w+|VERSION_MAX)\s+.+$", source, re.M))
fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_MAX_PAYLOAD 64
#define SPI_ID_SYSTEM_VERSION 3
#define FIRMWARE_VERSION "test-p4"
typedef struct {int soc; bool charging;} battery_snapshot_t;
typedef struct {uint16_t length;} spi_header_t;
static bool valid=true, spi_ok=true;
static battery_snapshot_t sample={73,true};
static bool battery_service_get(battery_snapshot_t *out){*out=sample;return valid;}
static int spi_bridge_send_command(int op,void *data,int length,spi_header_t *header,
 uint8_t *output,size_t capacity,int timeout){
 (void)op;(void)data;(void)length;(void)capacity;(void)timeout;
 if(!spi_ok)return -1;
 memcpy(output,"test-c5",7);header->length=7;return ESP_OK;
}
"""
tests = r"""
int main(void){
 uint8_t out[80];uint16_t length=0;
 assert(do_device_state(out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(length==19&&out[0]==73&&out[1]==1&&out[2]==1);
 assert(out[3]==7&&!memcmp(out+4,"test-p4",7));
 assert(out[11]==7&&!memcmp(out+12,"test-c5",7));
 valid=false;
 assert(do_device_state(out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(out[0]==255&&out[1]==0);
 valid=true;sample.charging=false;
 int values[]={-1,0,100,101,256};
 int expected[]={255,0,100,255,255};
 for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);i++){
  sample.soc=values[i];
  assert(do_device_state(out,sizeof(out),&length)==SPI_STATUS_OK);
  assert(out[0]==expected[i]&&out[1]==0);
 }
 spi_ok=false;
 assert(do_device_state(out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(length==12&&out[11]==0);
 memset(out,0xAA,sizeof(out));length=0;
 assert(do_device_state(out,1,&length)==SPI_STATUS_ERROR);
 assert(out[0]==0xAA&&length==0);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/"test.c").write_text(fixture+defines+"\n"+function+tests)
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
 subprocess.run([str(path/"test")],check=True)
print("Device state cached battery and framing tests passed")
