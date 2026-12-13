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

"""Run C5 passive BLE admission with the Companion AP coexistence policy."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_c5/components/Service/bluetooth/bluetooth_service.c').read_text()
wifi=(ROOT/'firmware_c5/components/Service/wifi/wifi_service.c').read_text()
def function(text,signature):
 start=text.index(signature);return text[start:text.index('\n}',start)+2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define BLE_HS_FOREVER INT32_MAX
#define BLE_GAP_SCAN_ITVL_MS(t) ((t)*1000/625)
#define BLE_GAP_SCAN_WIN_MS(t) ((t)*1000/625)
struct ble_gap_disc_params {uint16_t itvl,window;uint8_t filter_duplicates,passive;};
typedef void(*bluetooth_service_sniffer_cb_t)(void);
#define BLE_HS_EALREADY 7
#define BLE_SCAN_LIST_SIZE 2
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
static atomic_bool s_companion_ap_lease,s_is_scanning;
static atomic_flag s_lifecycle_busy=ATOMIC_FLAG_INIT;
static bool s_is_initialized=true,s_adv_requested;
static int s_scan_results[BLE_SCAN_LIST_SIZE],s_scan_count,s_scan_sem;
static bool disc_active=true;
static int cancel_failures,cancels,delays;
static bool ble_gap_disc_active(void){return disc_active;}
static int ble_gap_disc_cancel(void){cancels++;if(cancel_failures){cancel_failures--;return 9;}disc_active=false;return 0;}
static int xSemaphoreTake(int sem,int ticks){(void)sem;(void)ticks;return 0;}
static void vTaskDelay(int ticks){assert(ticks==100&&s_is_scanning);assert(atomic_flag_test_and_set(&s_lifecycle_busy));delays++;}
static void bluetooth_service_start_advertising(void){assert(!disc_active);}

static bluetooth_service_sniffer_cb_t s_sniffer_cb;
static bool running=true,s_has_fault;
static uint8_t s_own_addr_type;
static int gap_event,stops,starts,start_error;
static struct ble_gap_disc_params seen;
static bool bluetooth_service_is_running(void){return running;}
static void bluetooth_service_stop_advertising(void){stops++;}
static int ble_gap_disc(uint8_t address,int32_t duration,struct ble_gap_disc_params *params,int callback,void *ctx){(void)address;(void)callback;assert((duration==BLE_HS_FOREVER||duration==100)&&!ctx);seen=*params;starts++;return start_error;}
static void packet(void){}
"""
macros='\n'.join(line for line in source.splitlines() if line.startswith(('#define BLE_COMPANION_SCAN_','#define BLE_SCAN_MAX_MS','#define BLE_SCAN_MARGIN_MS','#define BLE_SCAN_CLEANUP_RETRY_MS')))+'\n'
test=r"""
int main(void){
 assert(!wifi_service_companion_ap_is_reserved());
 assert(bluetooth_service_start_sniffer(packet)==ESP_OK);
 assert(starts==1&&stops==1&&seen.itvl==0&&seen.window==0&&seen.passive==1&&!seen.filter_duplicates&&s_sniffer_cb==packet);
 s_companion_ap_lease=true;assert(wifi_service_companion_ap_is_reserved());
 assert(bluetooth_service_start_sniffer(packet)==ESP_OK);
 assert(seen.itvl==160&&seen.window==32&&seen.window<seen.itvl&&seen.passive==1&&!seen.filter_duplicates);
 start_error=1;assert(bluetooth_service_start_sniffer(packet)==ESP_FAIL&&s_has_fault&&!s_sniffer_cb);
 start_error=0;s_companion_ap_lease=false;assert(bluetooth_service_start_sniffer(packet)==ESP_OK&&seen.itvl==0&&seen.window==0);
 disc_active=true;cancel_failures=2;cancels=0;
 assert(bluetooth_service_stop_sniffer_checked()==ESP_FAIL&&s_sniffer_cb==packet&&disc_active);
 assert(bluetooth_service_stop_sniffer_checked()==ESP_FAIL&&s_sniffer_cb==packet&&disc_active);
 assert(bluetooth_service_stop_sniffer_checked()==ESP_OK&&!s_sniffer_cb&&!disc_active&&cancels==3);
 s_has_fault=false;disc_active=true;cancel_failures=2;cancels=0;delays=0;
 bluetooth_service_scan(100);
 assert(cancels==3&&delays==2&&!disc_active&&!s_is_scanning&&s_has_fault);
 assert(!atomic_flag_test_and_set(&s_lifecycle_busy));atomic_flag_clear(&s_lifecycle_busy);
 running=false;int count=starts;assert(bluetooth_service_start_sniffer(packet)==ESP_FAIL&&starts==count);
}
"""
code=source.split('#include')[0]+fixture+macros+function(wifi,'bool wifi_service_companion_ap_is_reserved(void) {')+function(source,'static void apply_scan_coexistence(struct ble_gap_disc_params *params) {')+function(source,'esp_err_t bluetooth_service_start_sniffer(')+function(source,'esp_err_t bluetooth_service_stop_sniffer_checked(')+function(source,'void bluetooth_service_scan(')+test
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(code)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('BLE Companion AP bounded window, default restoration and failure cleanup passed')
