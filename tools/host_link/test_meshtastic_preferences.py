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

"""Check actual Meshtastic preference persistence and commit error propagation."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
base=root/'firmware_p4/components/Applications/LoRa/meshtastic'
def function(file, signature):
 source=(base/file).read_text();start=source.index(signature)
 return source[start:source.index('\n}',start)+2]
body=function('meshtastic_nvs.c','esp_err_t mt_nvs_set_u32(')+function('meshtastic_regions.c','esp_err_t mt_region_save(')+function('meshtastic_presets.c','esp_err_t mt_preset_save(')
body+=function('meshtastic_nvs.c','esp_err_t mt_nvs_set_blob(')
body+=function('meshtastic_roles.c','esp_err_t mt_role_save(')
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef int mt_role_t;typedef int mt_rebr_mode_t;
#define MT_ROLE_COUNT 13
#define MT_ROLE_ROUTER 2
#define MT_ROLE_ROUTER_LATE 11
#define MT_ROLE_CLIENT_HIDDEN 8
#define MT_ROLE_REPEATER 4
#define MT_REBR_CORE_PORTNUMS_ONLY 5
#define MT_REBR_LOCAL_ONLY 2
#define MT_REBR_ALL_SKIP_DECODING 1
#define MT_REBR_ALL 0
#define MT_ROLE_NVS_KEY "role"
#define MT_REBR_NVS_KEY "rebr"
#define ESP_LOGW(...) ((void)0)
typedef int mt_region_t;
typedef int mt_preset_t;
typedef struct {const char *name;} mt_region_info_t;
typedef mt_region_info_t mt_preset_info_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define MT_REGION_NVS_KEY "region"
#define MT_PRESET_NVS_KEY "preset"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static bool s_is_inited;
static int s_handle=7,set_error,commit_error,sets,commits;
static int fail_commit_at;
static uint32_t written;
static const char *key_written;
static const mt_region_info_t entry={"TEST"};
static const mt_region_info_t *mt_region_info(int id){return id>=0&&id<27?&entry:NULL;}
static const mt_preset_info_t *mt_preset_info(int id){return id>=0&&id<10?&entry:NULL;}
static int nvs_set_u32(int handle,const char *key,uint32_t value){assert(handle==7);sets++;key_written=key;written=value;return set_error;}
static int nvs_set_blob(int handle,const char *key,const void *data,size_t length){assert(data&&length==3);return nvs_set_u32(handle,key,(uint32_t)length);}
static int nvs_commit(int handle){assert(handle==7);commits++;return commits==fail_commit_at?99:commit_error;}
"""
test=r"""
int main(void){
 assert(mt_region_save(1)==ESP_ERR_INVALID_STATE&&sets==0&&commits==0);
 s_is_inited=true;
 assert(mt_region_save(-1)==ESP_ERR_INVALID_ARG&&mt_region_save(27)==ESP_ERR_INVALID_ARG&&sets==0);
 assert(mt_preset_save(-1)==ESP_ERR_INVALID_ARG&&mt_preset_save(10)==ESP_ERR_INVALID_ARG&&sets==0);
 assert(mt_region_save(26)==ESP_OK&&written==26&&!strcmp(key_written,"region")&&commits==1);
 assert(mt_preset_save(7)==ESP_OK&&written==7&&!strcmp(key_written,"preset")&&commits==2);
 set_error=31;assert(mt_region_save(1)==31&&commits==2);assert(mt_preset_save(1)==31&&commits==2);
 set_error=0;commit_error=47;assert(mt_region_save(1)==47&&commits==3);assert(mt_preset_save(1)==47&&commits==4);
 commit_error=0;assert(mt_region_save(2)==ESP_OK&&commits==5);
 assert(mt_role_save(-1)==ESP_ERR_INVALID_ARG&&mt_role_save(13)==ESP_ERR_INVALID_ARG);
 for(int role=0;role<13;role++){
  int before=commits;assert(mt_role_save(role)==ESP_OK&&commits==before+2);
  assert(!strcmp(key_written,"rebr"));
  assert(written==(uint32_t)((role==2||role==11)?5:role==8?2:role==4?1:0));
 }
 int before=commits;set_error=31;assert(mt_role_save(2)==31&&commits==before);set_error=0;
 fail_commit_at=commits+1;assert(mt_role_save(2)==99&&commits==fail_commit_at);
 fail_commit_at=commits+2;assert(mt_role_save(2)==99&&commits==fail_commit_at);
 fail_commit_at=0;assert(mt_role_save(2)==ESP_OK);
 before=commits;assert(mt_nvs_set_blob("channels","abc",3)==ESP_OK&&commits==before+1);
 set_error=31;assert(mt_nvs_set_blob("channels","abc",3)==31&&commits==before+1);set_error=0;
 fail_commit_at=commits+1;assert(mt_nvs_set_blob("channels","abc",3)==99&&commits==fail_commit_at);
 s_is_inited=false;assert(mt_nvs_set_blob("channels","abc",3)==ESP_ERR_INVALID_STATE);
 puts("Meshtastic region/preset saves propagate initialization, write and commit failures");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+body+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
