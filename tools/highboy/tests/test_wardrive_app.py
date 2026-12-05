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

"""Run the actual wardrive parser and USB service under UBSan (set HB_SANITIZERS=address,undefined for ASan)."""

from pathlib import Path
import subprocess, tempfile
ROOT=Path(__file__).resolve().parents[3]
API=ROOT/'firmware_p4/components/Service/app_runtime'
WARD=ROOT/'firmware_p4/components/Service/wardrive'
with tempfile.TemporaryDirectory() as tmp:
 d=Path(tmp);(d/'freertos').mkdir()
 for name in ('freertos/FreeRTOS.h','freertos/task.h','tos_app_ctx.h','host_link_local_rf.h','esp_err.h'):
  (d/name).write_text('#pragma once\n')
 code=r"""
#include <assert.h>
#include <string.h>
#include "tos_api.h"
#include "wardrive.h"
#define pdMS_TO_TICKS(v) (v)
static int context, stop_flag, starts, stops, delay_count;
static bool ready=true,locked=false;
static uint32_t caps;
static void *task=(void*)1;
static wardrive_status_t status;
void *tos_app_ctx_current(void){return context ? &context : NULL;}
bool tos_app_cap_check(uint32_t c){return (caps&c)==c;}
void *xTaskGetCurrentTaskHandle(void){return task;}
bool host_local_rf_is_ready(void){return ready;}
bool host_local_rf_lock(unsigned timeout){(void)timeout;assert(!locked);locked=true;return true;}
void host_local_rf_unlock(void){assert(locked);locked=false;}
static int should_stop(void){return stop_flag;}
const tos_api_t *tos_api_get(void){static tos_api_t api={.should_stop=should_stop};return &api;}
bool wardrive_is_running(void){return status.running;}
esp_err_t wardrive_start_with_gps(uint8_t band,wardrive_gps_source_t source){assert(source==WARDRIVE_GPS_USB);assert(band<3);status.running=true;starts++;return ESP_OK;}
void wardrive_get_status(wardrive_status_t *out){*out=status;}
void wardrive_stop(void){status.stopping=true;stops++;}
void wardrive_pause(bool p){status.paused=p;}
void vTaskDelay(unsigned ms){assert(ms>0);delay_count++;status.running=false;}
#include "SOURCE"
int main(void){
 tos_wardrive_snapshot_t out;
 assert(ward_start(3)==ESP_ERR_INVALID_ARG);
 assert(ward_start(0)==ESP_ERR_NOT_SUPPORTED);
 context=1;caps=TOS_CAP_RADIO_RX|TOS_CAP_USB_HOST;
 assert(ward_start(0)==ESP_ERR_NOT_SUPPORTED);caps|=TOS_CAP_FS_WRITE;
 status.running=true;assert(ward_start(0)==ESP_ERR_INVALID_STATE);status.running=false;
 stop_flag=1;assert(ward_start(0)==ESP_ERR_INVALID_STATE);stop_flag=0;
 assert(ward_get(&out)==ESP_ERR_INVALID_STATE);
 assert(ward_start(2)==ESP_OK&&starts==1);
 task=(void*)2;assert(ward_stop()==ESP_ERR_INVALID_STATE);assert(ward_get(&out)==ESP_ERR_INVALID_STATE);
 tos_api_wardrive_cancel_owner(task);assert(stops==0);
 task=(void*)1;status.has_fix=true;status.fix.latitude=-22.5;status.fix.longitude=114.05;status.fix.hdop=1.2;
 strcpy(status.rows[0].ssid,"test");status.rows[0].rssi=-65;status.unique=10;
 assert(ward_get(&out)==ESP_OK&&out.has_fix&&out.unique==10&&out.latitude_e7==-225000000&&out.longitude_e7==1140500000);
 assert(out.rows[0].rssi==-65&&out.hdop_tenth==12);
 status.has_fix=false;assert(ward_get(&out)==ESP_OK&&out.latitude_e7==0&&out.longitude_e7==0);
 assert(ward_pause(true)==ESP_OK&&status.paused);
 assert(ward_stop()==ESP_OK&&status.running&&status.stopping);
 tos_api_wardrive_cancel_owner(task);assert(!status.running&&delay_count==1&&!s_owner&&!locked);
 assert(ward_start(1)==ESP_OK);status.running=false;assert(ward_get(&out)==ESP_OK&&!out.running&&!s_owner);
 assert(ward_start(0)==ESP_OK);tos_api_wardrive_cancel_owner(task);assert(!s_owner);
 return 0;
}
""".replace('SOURCE',str(API/'tos_api_wardrive.c'))
 (d/'test.c').write_text(code)
 subprocess.run(['clang','-std=c11','-g','-fsanitize=undefined','-I'+str(d),'-I'+str(API/'include'),'-I'+str(WARD/'include'),'-I'+str(ROOT/'firmware_p4/components/Drivers/usb_gps/include'),str(d/'test.c'),'-o',str(d/'test')],check=True)
 subprocess.run([str(d/'test')],check=True)
print('Wardrive ABI: permissions, ownership, snapshot, stop, cleanup and restart passed')
