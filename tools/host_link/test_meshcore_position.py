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

"""Check MeshCore position migration, failed saves and coherent advertisement reads."""
from pathlib import Path
import subprocess
import tempfile
import re
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/LoRa/meshcore/meshcore.c').read_text()
defines='\n'.join(re.findall(r'^#define MC_(?:NVS_KEY|LATITUDE|LONGITUDE|POSITION).*$',source,re.M))
state=source[source.index('static int32_t s_adv_lat'):source.index('static meshcore_radio_prefs_t')]
setter=source[source.index('esp_err_t meshcore_set_advert_latlon'):source.index('void meshcore_get_pub_key')]
getter=source[source.index('void meshcore_get_advert_latlon'):source.index('uint8_t meshcore_get_adv_type')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdatomic.h>
#include <stdio.h>
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NVS_NOT_FOUND 3
#define ESP_ERR_INVALID_SIZE 4
#define ESP_LOGI(tag,...) do{(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
#define ESP_LOGW ESP_LOGI
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define esp_err_to_name(error) "mock"
typedef int esp_err_t;
typedef int portMUX_TYPE;
static const char *TAG="test";
static int get_error=ESP_ERR_NVS_NOT_FOUND,set_error,legacy_error=ESP_ERR_NVS_NOT_FOUND,announcements,writes;
static int32_t stored[3];static size_t stored_size=12;static uint32_t legacy_enabled=1;
static int mc_nvs_get_blob(const char *key,void *out,size_t *size){(void)key;memcpy(out,stored,12);*size=stored_size;return get_error;}
static int mc_nvs_get_u32(const char *key,uint32_t *value){if(!strcmp(key,"has_latlon"))*value=legacy_enabled;else if(!strcmp(key,"adv_lat"))*value=(uint32_t)-23000000;else *value=44000000;return legacy_error;}
static int mc_nvs_set_blob(const char *key,const void *in,size_t size){assert(!strcmp(key,"adv_position")&&size==12);writes++;if(!set_error){memcpy(stored,in,size);get_error=0;}return set_error;}
static void meshcore_send_advert_throttled(void){announcements++;}
"""
checks=r"""
int main(void){
 int32_t lat,lon;bool enabled;
 assert(meshcore_set_advert_latlon(0,0,true)==ESP_ERR_INVALID_STATE&&writes==0);
 legacy_enabled=0;assert(load_position()==0);meshcore_get_advert_latlon(&lat,&lon,&enabled);assert(!enabled);
 legacy_enabled=1;legacy_error=0;assert(load_position()==0);meshcore_get_advert_latlon(&lat,&lon,&enabled);assert(enabled&&lat==-23000000&&lon==44000000);
 assert(meshcore_set_advert_latlon(90000001,0,true)==ESP_ERR_INVALID_ARG&&writes==0);
 set_error=9;assert(meshcore_set_advert_latlon(0,0,true)==9&&announcements==0);meshcore_get_advert_latlon(&lat,&lon,&enabled);assert(lat==-23000000);
 set_error=0;assert(meshcore_set_advert_latlon(90000000,-180000000,true)==0&&announcements==1);
 legacy_error=9;assert(load_position()==0);meshcore_get_advert_latlon(&lat,&lon,&enabled);assert(lat==90000000&&lon==-180000000);
 assert(meshcore_set_advert_latlon(1,2,false)==0&&announcements==2);assert(load_position()==0);meshcore_get_advert_latlon(&lat,&lon,&enabled);assert(!enabled&&!lat&&!lon);
 stored_size=11;assert(load_position()==ESP_ERR_INVALID_SIZE);assert(meshcore_set_advert_latlon(0,0,true)==ESP_ERR_INVALID_STATE);
 stored_size=12;stored[0]=2;assert(load_position()==ESP_ERR_INVALID_ARG);
 stored[0]=1;stored[1]=90000001;assert(load_position()==ESP_ERR_INVALID_ARG);
 get_error=9;assert(load_position()==9);
 get_error=ESP_ERR_NVS_NOT_FOUND;legacy_error=9;assert(load_position()==9);
 legacy_error=0;assert(load_position()==0);atomic_flag_test_and_set(&s_position_writer);assert(meshcore_set_advert_latlon(0,0,true)==ESP_ERR_INVALID_STATE);atomic_flag_clear(&s_position_writer);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include')[0]+fixture+defines+'\n'+state+setter+getter+checks)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('MeshCore position migration and persistence checks passed.')
