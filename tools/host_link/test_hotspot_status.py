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

"""Exercise the production C5 hotspot status adapter without radio mutation."""
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[2]
source = (root / 'firmware_c5/components/Service/spi_bridge/wifi_dispatcher.c').read_text()
start = source.index('#define WIFI_AP_STATUS_BYTES')
body = source[start:source.index('static int clamp_max_results', start)]
fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef int spi_status_t;
typedef int esp_err_t;
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define WIFI_IF_AP 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
typedef struct {struct {uint8_t ssid[32],password[64],ssid_len,channel,authmode,max_connection,ssid_hidden;} ap;} wifi_config_t;
static wifi_config_t saved;
static bool fail_alloc,fail_read;
static void *heap_caps_calloc(size_t n,size_t size,int caps){assert(caps==3);return fail_alloc?NULL:calloc(n,size);}
static int esp_wifi_get_config(int iface,wifi_config_t *out){assert(iface==1);if(fail_read)return 1;*out=saved;return 0;}
"""
test = r"""
int main(void){
 uint8_t out[40],len=0;memset(out,0xcc,sizeof(out));memcpy(saved.ap.ssid,"High Boy",8);saved.ap.ssid_len=8;saved.ap.channel=6;saved.ap.authmode=3;saved.ap.max_connection=4;memset(saved.ap.password,0xaa,64);
 assert(get_ap_status(out,&len)==0&&len==38);assert(out[0]==1&&out[1]==8&&out[2]==6&&out[3]==3&&out[4]==4&&out[5]==0);assert(!memcmp(out+6,"High Boy",8));for(int i=14;i<38;i++)assert(out[i]==0);assert(out[38]==0xcc);
 saved.ap.ssid_len=0;assert(get_ap_status(out,&len)==0&&out[1]==8);
 memset(saved.ap.ssid,'A',32);saved.ap.ssid_len=32;saved.ap.ssid_hidden=1;assert(get_ap_status(out,&len)==0&&out[1]==32&&out[5]==1);
 saved.ap.ssid_len=33;assert(get_ap_status(out,&len)==1);
 fail_read=true;assert(get_ap_status(out,&len)==1);fail_read=false;fail_alloc=true;assert(get_ap_status(out,&len)==1);
 puts("Hotspot status bounds, credential exclusion and allocation/read failure passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+body+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
