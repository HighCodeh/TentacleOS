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

"""Exercise temporary Wi-Fi AP acquisition and restoration from the actual service."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_c5/components/Service/wifi/wifi_service.c').read_text()
def function(name):
 start=source.index('esp_err_t '+name+'(void) {')
 return source[start:source.index('\n}',start)+2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
typedef int esp_err_t;
typedef int wifi_mode_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_TIMEOUT 2
#define WIFI_MODE_NULL 0
#define WIFI_MODE_STA 1
#define WIFI_MODE_AP 2
#define WIFI_MODE_APSTA 3
#define AP_CONFIG_LOCK_MS 100
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
static void *s_mutex=(void*)1;
static bool s_promiscuous_active,s_is_active,s_is_connected;
static bool s_companion_ap_lease,s_companion_ap_ready,s_companion_ap_borrowed,s_companion_was_active;
static wifi_mode_t s_companion_previous_mode,mode;
static int start_error,stop_error,set_error,locked=1,starts,stops;
static int xSemaphoreTake(void *m,int wait){(void)m;(void)wait;return locked;}
static void xSemaphoreGive(void *m){(void)m;}
static int esp_wifi_get_mode(wifi_mode_t *out){*out=mode;return 0;}
static int esp_wifi_set_mode(wifi_mode_t value){if(set_error)return set_error;mode=value;return 0;}
static int start_radio(void){starts++;return start_error;}
static int esp_wifi_stop(void){stops++;return stop_error;}
"""
test=r"""
int main(void){
 assert(wifi_service_companion_ap_borrow()==1);
 assert(wifi_service_companion_ap_return()==0);
 mode=WIFI_MODE_STA;s_is_active=true;s_is_connected=true;
 assert(wifi_service_companion_ap_start()==0);assert(mode==WIFI_MODE_APSTA&&starts==0);
 assert(wifi_service_companion_ap_start()==0);assert(starts==0&&s_companion_ap_ready);
 assert(wifi_service_companion_ap_borrow()==0);
 assert(wifi_service_companion_ap_borrow()==1);
 assert(wifi_service_companion_ap_stop()==1);
 assert(s_companion_ap_ready&&s_companion_ap_lease&&mode==WIFI_MODE_APSTA&&stops==0);
 locked=0;assert(wifi_service_companion_ap_return()==2);assert(s_companion_ap_borrowed);
 locked=1;assert(wifi_service_companion_ap_return()==0);
 assert(wifi_service_companion_ap_return()==0);
 assert(wifi_service_companion_ap_stop()==0);assert(mode==WIFI_MODE_STA&&s_is_active&&s_is_connected&&stops==0);
 mode=WIFI_MODE_APSTA;s_is_active=false;
 assert(wifi_service_companion_ap_start()==0);assert(starts==1&&s_is_active);
 stop_error=2;assert(wifi_service_companion_ap_stop()==2);assert(s_companion_ap_lease);
 assert(wifi_service_companion_ap_start()==1);assert(!s_companion_ap_ready&&starts==1);
 stop_error=0;assert(wifi_service_companion_ap_stop()==0);assert(!s_is_active&&!s_companion_ap_lease);
 mode=WIFI_MODE_NULL;start_error=2;
 assert(wifi_service_companion_ap_start()==2);assert(s_companion_ap_lease);
 assert(wifi_service_companion_ap_borrow()==1);
 int failed_starts=starts;
 assert(wifi_service_companion_ap_start()==1);assert(starts==failed_starts&&!s_companion_ap_ready);
 assert(wifi_service_companion_ap_stop()==0);assert(mode==WIFI_MODE_NULL);
 start_error=0;set_error=2;assert(wifi_service_companion_ap_start()==2);
 assert(wifi_service_companion_ap_stop()==2);assert(s_companion_ap_lease);
 assert(wifi_service_companion_ap_start()==1);assert(!s_companion_ap_ready);
 set_error=0;assert(wifi_service_companion_ap_stop()==0);
 s_promiscuous_active=true;assert(wifi_service_companion_ap_start()==1);assert(!s_companion_ap_lease);
 s_promiscuous_active=false;locked=0;assert(wifi_service_companion_ap_start()==2);
 puts("Companion AP auto-start, radio restoration and retained cleanup passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+function('wifi_service_companion_ap_start')+function('wifi_service_companion_ap_borrow')+function('wifi_service_companion_ap_return')+function('wifi_service_companion_ap_stop')+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
