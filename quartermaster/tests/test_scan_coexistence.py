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

"""Check connected passive scans without changing or stopping the station."""
from pathlib import Path
import os
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_c5/components/Service/wifi/wifi_service.c').read_text()
body=source[source.index('#define WARD_HOME_DWELL_MS'):source.index('static esp_err_t configure_radio(void) {')]
prefix=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef int esp_err_t;
typedef unsigned wifi_mode_t;
typedef unsigned wifi_band_mode_t;
typedef struct {int unused;} wifi_ap_record_t;
typedef struct {bool show_hidden;unsigned scan_type;struct {unsigned passive;} scan_time;unsigned home_chan_dwell_time;} wifi_scan_config_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define WIFI_MODE_NULL 0
#define WIFI_MODE_STA 1
#define WIFI_MODE_APSTA 3
#define WIFI_SCAN_TYPE_PASSIVE 1
#define SPI_WARD_SCAN_CONNECTED 0x80
#define SPI_WARD_MAX_RECORDS 64
#define SCAN_ACTIVE_MAX_MS 300
#define pdTRUE 1
static void *s_mutex=(void *)1,*s_hopper_task_handle;
static bool s_promiscuous_active,s_companion_ap_lease,s_is_active,s_is_connected;
static unsigned current_mode,current_band,scans,starts,stops,sets,clears,fail_scan;
static int xSemaphoreTake(void *m,unsigned timeout){assert(m&&timeout==0);return 1;}
static void xSemaphoreGive(void *m){assert(m);}
static unsigned band_mode_from_selector(uint8_t band){return band;}
static int esp_wifi_get_mode(unsigned *out){*out=current_mode;return 0;}
static int esp_wifi_get_band_mode(unsigned *out){*out=current_band;return 0;}
static int esp_wifi_set_mode(unsigned mode){current_mode=mode;sets++;return 0;}
static int esp_wifi_set_band_mode(unsigned mode){current_band=mode;sets++;return 0;}
static int esp_wifi_start(void){starts++;return 0;}
static int esp_wifi_stop(void){stops++;return 0;}
static int esp_wifi_clear_ap_list(void){clears++;return 0;}
static int esp_wifi_scan_start(const wifi_scan_config_t *config,bool block){
 assert(block&&config->show_hidden&&config->scan_type==WIFI_SCAN_TYPE_PASSIVE);
 if(s_is_active)assert(config->home_chan_dwell_time==50&&config->scan_time.passive==120);
 scans++;return fail_scan?ESP_ERR_INVALID_STATE:ESP_OK;
}
static int esp_wifi_scan_get_ap_num(uint16_t *out){*out=5;return 0;}
static int esp_wifi_scan_get_ap_records(uint16_t *count,wifi_ap_record_t *out){assert(*count==64&&out);*count=5;return 0;}
"""
suffix=r"""
int main(void){
 wifi_ap_record_t rows[64];uint16_t count,total;
 current_mode=WIFI_MODE_STA;s_is_active=s_is_connected=true;
 assert(wifi_service_ward_scan(0x80,rows,&count,&total)==ESP_OK&&count==5&&total==5);
 assert(scans==1&&!stops&&!starts&&!sets&&current_mode==WIFI_MODE_STA);
 current_mode=WIFI_MODE_APSTA;fail_scan=1;
 assert(wifi_service_ward_scan(0x80,rows,&count,&total)==ESP_ERR_INVALID_STATE&&count==0);
 assert(!stops&&!starts&&!sets&&current_mode==WIFI_MODE_APSTA);
 fail_scan=0;s_companion_ap_lease=true;
 assert(wifi_service_ward_scan(0x80,rows,&count,&total)==ESP_ERR_INVALID_STATE&&!stops);
 s_companion_ap_lease=false;current_band=1;
 assert(wifi_service_ward_scan(0x80,rows,&count,&total)==ESP_ERR_INVALID_STATE&&current_band==1&&!sets);
 assert(wifi_service_ward_scan(0,rows,&count,&total)==ESP_ERR_INVALID_STATE&&!stops);
 s_is_active=s_is_connected=false;current_mode=WIFI_MODE_NULL;current_band=0;
 assert(wifi_service_ward_scan(0,rows,&count,&total)==ESP_OK&&count==5&&starts==1&&stops==1&&current_mode==WIFI_MODE_NULL);
 assert(wifi_service_ward_scan(0x83,rows,&count,&total)==ESP_ERR_INVALID_ARG);
 puts("PASS: actual passive-scan function preserves connected STA/APSTA on success/failure, excludes foreign leases, and retains stock temporary-radio cleanup");
}
"""
with tempfile.TemporaryDirectory(prefix='qm-connected-scan-') as tmp:
    path=Path(tmp)/'test.c';path.write_text(prefix+body+suffix)
    binary=Path(tmp)/('test.exe' if os.name=='nt' else 'test')
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',str(path),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
