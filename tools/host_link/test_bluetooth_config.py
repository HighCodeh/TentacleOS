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

"""Check production BLE preferences without starting a radio or changing global JSON hooks."""
from pathlib import Path
import sys
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_c5/components/Service/bluetooth/bluetooth_service.c').read_text()
cjson=ROOT/'tools/dependencies/build/managed_components/espressif__cjson/cJSON'
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "cJSON.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NO_MEM 0x101
#define BLE_NAME_MAX_LEN 31
#define BLE_CONFIG_MAX_BYTES 512
#define BLE_DEFAULT_NAME "Darth Maul"
#define BLE_ADVERTISED_NAME_MAX 29
#define CONFIG_BT_NIMBLE_MAX_CONNECTIONS 3
#define DEFAULT_MAX_CONN 3
#define BLE_ANNOUNCE_CONFIG_FILE "config/bluetooth/ble_announce.conf"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static char *stored;
static bool mounted=true,allocation_fails,read_fails,write_fails;
static int writes;
static bool storage_assets_is_mounted(void){return mounted;}
static int storage_assets_get_file_size(const char *path,size_t *size){(void)path;*size=stored?strlen(stored):0;return stored?ESP_OK:ESP_ERR_NOT_FOUND;}
static int storage_assets_read_file(const char *path,uint8_t *out,size_t size,size_t *actual){(void)path;if(read_fails)return ESP_FAIL;memcpy(out,stored,size);*actual=size;return ESP_OK;}
static void *heap_caps_malloc(size_t size,int caps){assert(caps==3);return allocation_fails?NULL:malloc(size);}
static int storage_assets_write_file(const char *path,const char *text){(void)path;if(write_fails)return ESP_FAIL;free(stored);stored=strdup(text);writes++;return ESP_OK;}
'''
functions='\n'.join(extract(source,signature) for signature in [
 'esp_err_t bluetooth_service_get_announce_config(char *out_name, size_t capacity, uint8_t *out_max_conn) {',
 'esp_err_t bluetooth_service_save_announce_config(const char *name, uint8_t max_conn) {'])
tests=r'''
int main(void){
 char name[32];uint8_t peers;
 assert(bluetooth_service_get_announce_config(name,sizeof(name),&peers)==0&&!strcmp(name,"Darth Maul")&&peers==3&&writes==0);
 assert(bluetooth_service_save_announce_config("Highboy",2)==0);
 assert(bluetooth_service_get_announce_config(name,sizeof(name),&peers)==0&&!strcmp(name,"Highboy")&&peers==2);
 assert(bluetooth_service_save_announce_config("",2)==ESP_ERR_INVALID_ARG);
 assert(bluetooth_service_save_announce_config("x",4)==ESP_ERR_INVALID_ARG);
 assert(bluetooth_service_get_announce_config(name,31,&peers)==ESP_ERR_INVALID_ARG);
 allocation_fails=true;assert(bluetooth_service_get_announce_config(name,32,&peers)==ESP_ERR_NO_MEM);allocation_fails=false;
 read_fails=true;assert(bluetooth_service_get_announce_config(name,32,&peers)==ESP_FAIL);read_fails=false;
 write_fails=true;assert(bluetooth_service_save_announce_config("Changed",1)==ESP_FAIL);write_fails=false;
 assert(bluetooth_service_get_announce_config(name,32,&peers)==0&&!strcmp(name,"Highboy"));
 const char *invalid[]={"", "[]", "{}", "{\"ssid\":\"ok\",\"max_conn\":1.5}", "{\"ssid\":\"ok\",\"max_conn\":0}", "{\"ssid\":{\"nested\":true}}", "{\"ssid\":\"a\\u0000b\",\"max_conn\":1}", "{\"ssid\":\"ok\",\"max_conn\":1} trailing"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){free(stored);stored=strdup(invalid[i]);assert(bluetooth_service_get_announce_config(name,32,&peers)!=0&&!name[0]&&!peers);}
 free(stored);stored=calloc(514,1);memset(stored,'x',513);assert(bluetooth_service_get_announce_config(name,32,&peers)==ESP_ERR_INVALID_SIZE);
 mounted=false;assert(bluetooth_service_get_announce_config(name,32,&peers)==ESP_ERR_INVALID_STATE);free(stored);
 puts("BLE saved settings: bounds, PSRAM failure, corrupt storage, checked writes and no radio initialization passed");
}
'''
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(source.split('#include',1)[0]+fixture+functions+tests)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations','-fsanitize=address,undefined','-I'+str(cjson),str(path/'test.c'),str(cjson/'cJSON.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
