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

"""Validate the production read-only device identity adapter and output bounds."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-identity-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("#define ESP_LOGW(tag,...) ((void)(tag))\n")
    (p/"esp_mac.h").write_text("#include <stdint.h>\n#define ESP_OK 0\nint esp_efuse_mac_get_default(uint8_t *);\n")
    (p/"esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_ERROR};\n#define SPI_ID_HOST_IDENTITY 0x79\n")
    (p/"test.c").write_text(r"""
#include "host_link_identity.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static int calls,error;
int esp_efuse_mac_get_default(uint8_t *out){calls++;memcpy(out,"ABCDEF",6);return error;}
int64_t esp_timer_get_time(void){return 90061000000LL;}
int main(void){uint8_t out[44]={0};out[43]=0xAA;uint16_t n=99;uint32_t uptime=0;
 assert(host_identity_handle(0x79,0,0,out,43,&n)==0&&n==43&&out[0]==1&&out[43]==0xAA);
 assert(memcmp(out+1,"ABCDEF",6)==0);memcpy(&uptime,out+7,4);assert(uptime==90061);assert(strcmp((char*)out+11,"HighBoy V2")==0);
 assert(host_identity_handle(0x79,0,1,out,43,&n)==SPI_STATUS_INVALID_ARG&&n==0);
 assert(host_identity_handle(0x79,0,0,out,42,&n)==SPI_STATUS_INVALID_ARG);
 assert(host_identity_handle(0x79,0,0,0,43,&n)==SPI_STATUS_INVALID_ARG);
 assert(host_identity_handle(0x79,0,0,out,43,0)==SPI_STATUS_INVALID_ARG);
 assert(host_identity_handle(0x78,0,0,out,43,&n)==SPI_STATUS_UNSUPPORTED&&calls==1);
 error=1;assert(host_identity_handle(0x79,0,0,out,43,&n)==SPI_STATUS_ERROR&&n==0&&out[43]==0xAA);
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_identity.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("Identity adapter: bounded snapshot, exact admission and MAC failure passed.")
