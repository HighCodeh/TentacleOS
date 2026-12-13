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

"""Exercise the board probe adapter with bounded batches and driver failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-i2c-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("#define ESP_LOGW(tag,...) ((void)(tag))\n")
    (p/"i2c_init.h").write_text("#include <stdint.h>\ntypedef void *i2c_master_bus_handle_t; void *i2c_get_bus(void); int i2c_master_probe(void*,uint16_t,int);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_ERROR};\n#define SPI_ID_HOST_I2C_SCAN 0x84\n")
    (p/"test.c").write_text(r"""
#include "host_link_i2c_scan.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static int calls,missing;
void *i2c_get_bus(void){return missing?0:(void*)1;}
int i2c_master_probe(void *bus,uint16_t addr,int timeout){assert(bus==(void*)1&&timeout==20&&addr>=8&&addr<=0x77);calls++;return addr==8?0:0x107;}
int main(void){uint8_t out[20],req[]={8,4};uint16_t length=99;memset(out,0xAA,sizeof(out));
 assert(host_i2c_scan_handle(0x84,req,2,out,19,&length)==0&&length==19&&out[0]==1&&out[1]==8&&out[2]==4&&out[19]==0xAA&&calls==4);
 int32_t error;memcpy(&error,out+7,4);assert(error==0x107);
 req[0]=0x77;assert(host_i2c_scan_handle(0x84,req,2,out,19,&length)==SPI_STATUS_INVALID_ARG&&length==0&&calls==4);
 req[1]=1;assert(host_i2c_scan_handle(0x84,req,2,out,19,&length)==0&&calls==5);for(int i=7;i<19;i++)assert(out[i]==0);
 missing=1;assert(host_i2c_scan_handle(0x84,req,2,out,19,&length)==SPI_STATUS_ERROR&&calls==5);
 assert(host_i2c_scan_handle(0x84,req,2,out,18,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_i2c_scan_handle(0x84,0,2,out,19,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_i2c_scan_handle(0x84,req,2,0,19,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_i2c_scan_handle(0x84,req,2,out,19,0)==SPI_STATUS_INVALID_ARG);
 assert(host_i2c_scan_handle(0x83,req,2,out,19,&length)==SPI_STATUS_UNSUPPORTED);
 return 0;
}
""")
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_i2c_scan.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("I2C probe bounds and native error preservation passed")
