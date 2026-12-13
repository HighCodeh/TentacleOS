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

"""Check production Companion Radio Lab encoding and scoped cleanup requests."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_lora_lab.c').read_text()
header=(root/'firmware_p4/components/Applications/LoRa/session/include/lora_lab.h').read_text()
types=header[header.index('typedef enum'):header.index('/**')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define SPI_ID_LORACHAT_LAB_START 0x19
#define SPI_ID_LORACHAT_LAB_STOP 0x1A
#define SPI_ID_LORACHAT_LAB_STATUS 0x1B
#define SPI_ID_LORACHAT_LAB_RESET 0x1C
#define ESP_LOGI(tag,...) do{(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
#define ESP_LOGW ESP_LOGI
#define esp_err_to_name(error) "mock"
static int start_error,stop_error,starts,stops,resets;static bool acquired=true;
static void led_signal_warning(void){}
static void led_signal_info(void){}
static int lora_lab_start_owned(uint32_t frequency,const void *owner,bool *owned){assert(frequency==433920000&&owner);starts++;*owned=acquired;return start_error;}
static int lora_lab_stop_owned(const void *owner){assert(owner);stops++;return stop_error;}
static int lora_lab_reset_owned(const void *owner){assert(owner);resets++;return 0;}
"""
state=r"""
static void lora_lab_get_snapshot(lora_lab_snapshot_t *out){*out=(lora_lab_snapshot_t){.state=LORA_LAB_RX,.frequency_hz=433920000,.rssi_samples=4,.rssi_now_dbm=-110,.rx_packets=2,.last_packet_len=20,.last_packet_snr_db=-3,.last_packet_prefix={0xAA},.device_errors=0x1234};}
"""
checks=r"""
int main(void){
 uint8_t out[54],request[4];uint16_t length;uint32_t frequency=433920000;memcpy(request,&frequency,4);memset(out,0xDD,sizeof(out));
 assert(host_lora_lab_handle(0x1A,NULL,0,out,54,&length)==0&&!out[0]&&stops==0);
 assert(host_lora_lab_handle(0x1C,NULL,0,out,54,&length)==SPI_STATUS_BUSY&&resets==0);
 assert(host_lora_lab_handle(0x1B,NULL,0,out,52,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_lora_lab_handle(0x19,request,3,out,54,&length)==SPI_STATUS_INVALID_ARG&&starts==0);
 assert(host_lora_lab_handle(0x19,request,4,out,54,&length)==0&&host_lora_lab_is_active());
 assert(host_lora_lab_handle(0x19,request,4,out,54,&length)==SPI_STATUS_BUSY&&starts==1);
 assert(host_lora_lab_handle(0x1B,NULL,0,out,54,&length)==0&&length==53&&out[0]==1&&out[1]==LORA_LAB_RX&&out[2]&&!out[3]);
 assert(out[20]==146&&out[21]==255&&out[35]==20&&out[38]==253&&out[39]==0xAA&&out[51]==0x34&&out[52]==0x12&&out[53]==0xDD);
 assert(host_lora_lab_handle(0x1C,NULL,0,out,54,&length)==0&&resets==1);
 stop_error=9;assert(host_lora_lab_handle(0x1A,NULL,0,out,54,&length)==0&&out[0]);
 assert(host_lora_lab_handle(0x1C,NULL,0,out,54,&length)==SPI_STATUS_BUSY&&resets==1);
 stop_error=0;assert(!host_lora_lab_is_active());
 start_error=9;acquired=false;int before=stops;assert(host_lora_lab_handle(0x19,request,4,out,54,&length)==SPI_STATUS_ERROR&&!host_lora_lab_is_active()&&stops==before);
 acquired=true;stop_error=9;assert(host_lora_lab_handle(0x19,request,4,out,54,&length)==SPI_STATUS_ERROR&&host_lora_lab_is_active());stop_error=0;assert(!host_lora_lab_is_active());
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include')[0]+fixture+types+state+source[source.index('#define LAB_WIRE_BYTES'):]+checks)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('Companion Radio Lab wire and cleanup checks passed.')
