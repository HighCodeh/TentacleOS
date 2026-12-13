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

"""Validate production tracker samples without a local callback."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract
source=(ROOT / "firmware_c5/components/Service/bluetooth/bluetooth_service.c").read_text()
header=(ROOT / "firmware_c5/components/Service/bluetooth/include/bluetooth_service.h").read_text()
start=header.index("typedef struct {\n  bool is_active;")
kind=header[start:header.index("} bluetooth_service_tracker_snapshot_t;",start)+len("} bluetooth_service_tracker_snapshot_t;")]
body=extract(source,"esp_err_t bluetooth_service_get_tracker_snapshot(bluetooth_service_tracker_snapshot_t *out_snapshot) {")
sample=source[source.index("      int64_t seen_us = esp_timer_get_time();"):source.index("      struct ble_hs_adv_fields fields;",source.index("      int64_t seen_us = esp_timer_get_time();"))]
fixture=r"""
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
#include <limits.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 2
#define BLE_MAC_LEN 6
#define BLE_TRACKER_US_PER_MS 1000
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
static bool s_is_tracker_active,s_has_tracker_sample;
static uint8_t s_tracker_target_addr[6];
static int8_t s_tracker_rssi;
static int64_t s_tracker_seen_us, now;
static uint32_t s_tracker_generation=1;
static void *arg=(void *)1;
static int64_t esp_timer_get_time(void){return now;}
static void (*tracker_cb)(int);
struct event {struct {struct {uint8_t val[6];} addr;int8_t rssi;} disc;};
"""
cases=r"""
int main(void){
 bluetooth_service_tracker_snapshot_t snapshot;
 assert(bluetooth_service_get_tracker_snapshot(NULL)==ESP_ERR_INVALID_ARG);
 assert(bluetooth_service_get_tracker_snapshot(&snapshot)==ESP_OK&&!snapshot.is_active&&!snapshot.has_sample&&snapshot.age_ms==UINT32_MAX);
 s_is_tracker_active=true;s_tracker_target_addr[0]=42;
 struct event e={.disc={.addr={{41}},.rssi=-55}};
 now=1000000;publish(&e);bluetooth_service_get_tracker_snapshot(&snapshot);assert(!snapshot.has_sample);
 e.disc.addr.val[0]=42;arg=(void *)2;publish(&e);bluetooth_service_get_tracker_snapshot(&snapshot);assert(!snapshot.has_sample);arg=(void *)1;publish(&e);now+=500000;
 bluetooth_service_get_tracker_snapshot(&snapshot);assert(snapshot.is_active&&snapshot.has_sample&&snapshot.rssi==-55&&snapshot.age_ms==500&&snapshot.address[0]==42);
 now=INT64_C(6000000000000);bluetooth_service_get_tracker_snapshot(&snapshot);assert(snapshot.age_ms==UINT32_MAX);
 s_is_tracker_active=false;e.disc.rssi=-20;publish(&e);bluetooth_service_get_tracker_snapshot(&snapshot);assert(!snapshot.has_sample&&snapshot.rssi==-55);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-tracker-") as directory:
 path=Path(directory);(path/'test.c').write_text(fixture+kind+body+'\nstatic int publish(struct event *event){\n'+sample+'return 0;}\n'+cases)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Tracker callback-free samples, target filtering, age saturation and stopped validity passed')
p4=(ROOT / 'firmware_p4/components/Service/bluetooth/bluetooth_service.c').read_text()
p4_body=extract(p4,'esp_err_t bluetooth_service_get_tracker_snapshot(bluetooth_service_tracker_snapshot_t *out_snapshot) {')
p4_fixture=r'''
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
typedef struct {uint16_t length;} spi_header_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_RESPONSE 3
#define SPI_ID_BT_TRACKER_STATUS 0x027b
#define SPI_TIMEOUT_MS 2000
#define BLE_MAC_LEN 6
#define BLE_TRACKER_STATUS_LEN 14
#define BLE_TRACKER_STATUS_VERSION 1
#define BLE_TRACKER_AGE_OFFSET 10
#define BLE_TRACKER_ADDRESS_OFFSET 4
#define BLE_TRACKER_BYTE_BITS 8
static uint8_t wire[14]={1,1,1,201,42,0,0,0,0,0,0xf4,1,0,0};
static uint16_t length=14;
static int failure;
static int spi_bridge_send_command(unsigned cmd,const void *input,unsigned input_len,spi_header_t *h,uint8_t *out,size_t capacity,unsigned timeout){
 assert(cmd==SPI_ID_BT_TRACKER_STATUS&&!input&&!input_len&&capacity==14&&timeout==2000);
 memcpy(out,wire,14);h->length=length;return failure;
}
'''
p4_cases=r'''
int main(void){
 bluetooth_service_tracker_snapshot_t snapshot;
 assert(bluetooth_service_get_tracker_snapshot(NULL)==ESP_ERR_INVALID_ARG);
 assert(bluetooth_service_get_tracker_snapshot(&snapshot)==0&&snapshot.is_active&&snapshot.has_sample&&snapshot.rssi==-55&&snapshot.age_ms==500&&snapshot.address[0]==42);
 failure=7;assert(bluetooth_service_get_tracker_snapshot(&snapshot)==7&&!snapshot.has_sample&&!snapshot.is_active);
 failure=0;length=13;assert(bluetooth_service_get_tracker_snapshot(&snapshot)==ESP_ERR_INVALID_RESPONSE);
 length=14;wire[0]=2;assert(bluetooth_service_get_tracker_snapshot(&snapshot)==ESP_ERR_INVALID_RESPONSE);
 wire[0]=1;wire[1]=0;assert(bluetooth_service_get_tracker_snapshot(&snapshot)==ESP_ERR_INVALID_RESPONSE);
 wire[2]=0;assert(bluetooth_service_get_tracker_snapshot(&snapshot)==0&&!snapshot.has_sample);
}
'''
with tempfile.TemporaryDirectory(prefix='highboy-tracker-wire-') as directory:
 path=Path(directory);(path/'test.c').write_text(p4_fixture+kind+p4_body+p4_cases)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('P4 tracker signed RSSI, little-endian age, invalid framing and stale-result clearing passed')

stop_body=extract(source,'esp_err_t bluetooth_service_stop_tracker_checked(void) {')
stop_fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define BLE_HS_EALREADY 2
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define ESP_LOGI(...) ((void)0)
static bool s_is_tracker_active,s_has_tracker_sample,s_is_initialized=true,discovery=true;
static void (*s_tracker_cb)(int);
static int calls,result;
static bool ble_gap_disc_active(void){return discovery;}
static int ble_gap_disc_cancel(void){calls++;return result;}
"""
stop_cases=r"""
int main(void){
 assert(bluetooth_service_stop_tracker_checked()==0&&calls==0);
 s_is_tracker_active=s_has_tracker_sample=true;result=3;
 assert(bluetooth_service_stop_tracker_checked()==ESP_FAIL&&s_is_tracker_active&&s_has_tracker_sample&&calls==1);
 result=0;assert(bluetooth_service_stop_tracker_checked()==0&&!s_is_tracker_active&&!s_has_tracker_sample&&calls==2);
 assert(bluetooth_service_stop_tracker_checked()==0&&calls==2);
 s_is_tracker_active=true;result=BLE_HS_EALREADY;assert(bluetooth_service_stop_tracker_checked()==0&&!s_is_tracker_active);
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-tracker-stop-') as directory:
 path=Path(directory);(path/'test.c').write_text(stop_fixture+stop_body+stop_cases)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Tracker stop preserves failed cleanup, retries and never cancels an unowned discovery')
