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

"""Check complete charger register snapshots and failed-read isolation."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-power-regs-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("#define ESP_LOGW(tag,...) ((void)(tag))\n")
    (p/"bq25896.h").write_text("#include <stdint.h>\n#define ESP_OK 0\n#define BQ25896_REGISTER_COUNT 21\nint bq25896_dump_registers(uint8_t*);const char *esp_err_to_name(int);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED};\n#define SPI_ID_HOST_POWER_REGISTERS 0x83\n")
    (p/"test.c").write_text(r"""
#include "host_link_power_regs.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static int calls,error;
int bq25896_dump_registers(uint8_t *out){calls++;for(int i=0;i<21;i++)out[i]=i+1;return error;}
const char *esp_err_to_name(int e){return "test";}
int main(void){uint8_t out[28];uint16_t length=99;memset(out,0xAA,sizeof(out));
 assert(host_power_regs_handle(0x83,NULL,0,out,27,&length)==0&&length==27&&out[0]==1&&out[5]==21&&out[27]==0xAA);
 for(int i=0;i<21;i++)assert(out[6+i]==i+1);
 assert(host_power_regs_handle(0x83,NULL,1,out,27,&length)==SPI_STATUS_INVALID_ARG&&length==0);
 assert(host_power_regs_handle(0x83,NULL,0,out,26,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_power_regs_handle(0x83,NULL,0,NULL,27,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_power_regs_handle(0x83,NULL,0,out,27,NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_power_regs_handle(0x84,NULL,0,out,27,&length)==SPI_STATUS_UNSUPPORTED&&calls==1);
 error=0x107;assert(host_power_regs_handle(0x83,NULL,0,out,27,&length)==0&&length==27&&out[5]==0&&out[27]==0xAA);
 int32_t actual;memcpy(&actual,out+1,4);assert(actual==error);
 for(int i=6;i<27;i++)assert(out[i]==0);
 return 0;
}
""")
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_power_regs.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("Power register adapter exact bounds and partial-read suppression passed")
