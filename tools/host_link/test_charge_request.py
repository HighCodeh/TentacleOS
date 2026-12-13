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

"""Exercise production asynchronous SD test admission and cleanup with task fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-charge-request-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n")
    (p/"led_control.h").write_text("void led_signal_info(void);void led_signal_warning(void);\n")
    (p/"battery_service.h").write_text("#include <stdbool.h>\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_TIMEOUT 263\nint battery_service_request_charge(bool);const char *esp_err_to_name(int);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};\n#define SPI_ID_HOST_CHARGE_REQUEST 0x78\n")
    (p/"test.c").write_text(r"""
#include "host_link_charge.h"
#include "battery_service.h"
#include "spi_protocol.h"
#include <assert.h>
#include <stddef.h>
static int calls,error,infos,warnings;static bool last;
int battery_service_request_charge(bool enabled){calls++;last=enabled;return error;}
void led_signal_info(void){infos++;}void led_signal_warning(void){warnings++;}
const char *esp_err_to_name(int e){return "fake";}
int main(void){
 uint8_t input=1,out[2]={0,0xAA};uint16_t length=99;
 assert(host_charge_handle(0x78,&input,1,out,1,&length)==0&&length==1&&out[0]==1&&out[1]==0xAA&&last);
 input=0;assert(host_charge_handle(0x78,&input,1,out,1,&length)==0&&!last&&!out[0]&&infos==2);
 input=2;assert(host_charge_handle(0x78,&input,1,out,1,&length)==SPI_STATUS_INVALID_ARG&&length==0);input=1;
 assert(host_charge_handle(0x78,&input,2,out,1,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_charge_handle(0x78,&input,1,out,0,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_charge_handle(0x78,NULL,1,out,1,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_charge_handle(0x79,&input,1,out,1,&length)==SPI_STATUS_UNSUPPORTED);assert(calls==2);
 error=ESP_ERR_TIMEOUT;assert(host_charge_handle(0x78,&input,1,out,1,&length)==SPI_STATUS_BUSY&&length==0);
 error=259;assert(host_charge_handle(0x78,&input,1,out,1,&length)==SPI_STATUS_ERROR&&length==0&&infos==2&&warnings==2);
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_charge.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("Charge request adapter: exact admission, guarded service calls, failures and output bounds passed.")
