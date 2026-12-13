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

"""Check actual channel mutations propagate persistence and crypto failures."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
base=root/'firmware_p4/components/Applications/LoRa/meshtastic'
source=(base/'meshtastic_channels.c').read_text()
source='\n'.join(line for line in source.splitlines() if not line.startswith('#include'))
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_INVALID_SIZE 4
#define ESP_ERR_NO_MEM 5
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
static int locked;static bool allocation_fails;
#define portENTER_CRITICAL(lock) do{(void)(lock);assert(!locked);locked=1;}while(0)
#define portEXIT_CRITICAL(lock) do{(void)(lock);assert(locked);locked=0;}while(0)
static void *heap_caps_calloc(size_t count,size_t size,int caps){assert(!locked&&caps==3);return allocation_fails?NULL:calloc(count,size);}

#define ESP_LOGI(tag,...) do{(void)(tag);if(0)fprintf(stderr,__VA_ARGS__);}while(0)
#define ESP_LOGW(tag,...) ESP_LOGI(tag,__VA_ARGS__)
#define ESP_LOGE(tag,...) ESP_LOGI(tag,__VA_ARGS__)
static const char *esp_err_to_name(int error){(void)error;return "test";}
#define MT_MAX_CHANNELS 8
#define MT_PSK_SIZE 16
typedef enum {MT_CH_DISABLED,MT_CH_PRIMARY,MT_CH_SECONDARY,MT_CH_COUNT} mt_channel_role_t;
typedef struct{bool is_used;mt_channel_role_t role;uint8_t psk[16],hash;char name[32];uint32_t id;}mt_channel_t;
typedef struct{const uint8_t *data;size_t size;}firmware_crypto_span_t;
static void esp_fill_random(void *data,size_t length){assert(!locked&&length==16);memset(data,0x7e,length);}
static int save_error,crypto_error,saves,read_length;
static bool inspect_during_save;
esp_err_t mt_channel_snapshot(uint8_t index,mt_channel_t *out);
esp_err_t mt_channel_set_id(uint8_t index,uint32_t id);
static int firmware_crypto_sha256(firmware_crypto_span_t span,uint8_t *out){assert(!locked&&span.size==16);memset(out,42,32);return crypto_error;}
static int mt_nvs_set_blob(const char *key,const void *data,size_t length){assert(!locked&&!strcmp(key,"channels")&&data&&length==8*sizeof(mt_channel_t));
 if(inspect_during_save){mt_channel_t old;assert(mt_channel_snapshot(1,&old)==ESP_OK&&old.id==43);assert(mt_channel_set_id(1,99)==ESP_ERR_INVALID_STATE);}
 ++saves;return save_error;}
static int mt_nvs_get_blob(const char *key,void *data,size_t length){(void)key;(void)data;(void)length;assert(!locked);return read_length;}

"""
test=r"""
static const mt_channel_t *channel(uint8_t index){static mt_channel_t copy;assert(mt_channel_snapshot(index,&copy)==ESP_OK);return &copy;}
int main(void){
 mt_channel_t untouched;memset(&untouched,0xaa,sizeof(untouched));
 assert(mt_channel_snapshot(0,&untouched)==ESP_ERR_INVALID_STATE&&untouched.name[0]==(char)0xaa);
 allocation_fails=true;assert(mt_channels_init()==ESP_ERR_NO_MEM);allocation_fails=false;
 read_length=-1;assert(mt_channels_init()==ESP_FAIL&&saves==0);read_length=0;
 save_error=77;assert(mt_channels_init()==77&&mt_channel_snapshot(0,&untouched)==ESP_ERR_INVALID_STATE);save_error=0;saves=0;
 assert(mt_channels_init()==ESP_OK);assert(saves==1&&channel(0)->role==MT_CH_PRIMARY);
 int before=saves;assert(mt_channel_set(8,"x",NULL,MT_CH_PRIMARY)==ESP_ERR_INVALID_ARG&&saves==before);
 assert(mt_channel_set(1,"x",NULL,(mt_channel_role_t)-1)==ESP_ERR_INVALID_ARG&&saves==before);
 uint8_t key[16]={1};assert(mt_channel_set(1,"test",key,MT_CH_PRIMARY)==ESP_OK);
 assert(channel(0)->role==MT_CH_SECONDARY&&channel(1)->role==MT_CH_PRIMARY);
 uint8_t lookup_key[16],lookup_index=0;assert(mt_channel_lookup_by_hash(42,&lookup_index,lookup_key)&&lookup_index==0);
 lookup_key[0]=0;uint8_t next_key[16];assert(mt_channel_lookup_by_hash(42,NULL,next_key)&&next_key[0]!=lookup_key[0]);
 save_error=77;assert(mt_channel_set(1,"new",NULL,MT_CH_PRIMARY)==77);
 assert(mt_channel_disable(1)==77);assert(mt_channel_set_id(1,42)==77);
 assert(channel(1)->is_used&&!strcmp(channel(1)->name,"test")&&channel(1)->id==0);
 save_error=0;assert(mt_channel_set(1,"retry",key,MT_CH_SECONDARY)==ESP_OK);
 assert(mt_channel_set_id(1,43)==ESP_OK&&channel(1)->id==43);
 assert(mt_channel_disable(1)==ESP_OK&&!channel(1)->is_used);
 assert(mt_channel_disable(8)==ESP_ERR_INVALID_ARG&&mt_channel_set_id(8,1)==ESP_ERR_INVALID_ARG);
 crypto_error=1;before=saves;assert(mt_channel_set(1,"bad",key,MT_CH_SECONDARY)==ESP_FAIL&&saves==before);
 crypto_error=0;assert(mt_channel_rename(1,"created")==ESP_OK&&channel(1)->role==MT_CH_SECONDARY&&channel(1)->psk[0]==0x7e);
 assert(mt_channel_set(1,"primary",key,MT_CH_PRIMARY)==ESP_OK);
 assert(mt_channel_rename(1,"renamed")==ESP_OK&&channel(1)->role==MT_CH_PRIMARY&&channel(1)->psk[0]==1);
 assert(mt_channel_rename(1,"")==ESP_ERR_INVALID_ARG);
 inspect_during_save=true;assert(mt_channel_set_id(1,44)==ESP_OK);inspect_during_save=false;
 assert(channel(1)->id==44);
 allocation_fails=true;assert(mt_channel_set_id(1,45)==ESP_ERR_NO_MEM&&channel(1)->id==44);allocation_fails=false;
 read_length=1;assert(mt_channels_init()==ESP_ERR_INVALID_SIZE&&channel(1)->id==44);read_length=0;
 mt_channel_t retained;assert(mt_channel_snapshot(0,&retained)==ESP_OK);
 assert(mt_channel_snapshot(8,&retained)==ESP_ERR_INVALID_ARG);
 uint8_t copy[16];mt_channel_primary_psk(copy);copy[0]^=0xff;uint8_t again[16];mt_channel_primary_psk(again);assert(copy[0]!=again[0]);
 assert(mt_channel_set(1,"abcdefghijklmnopqrstuvwxyz123456789",key,MT_CH_SECONDARY)==ESP_ERR_INVALID_ARG);
 puts("Channel persistence errors, invalid slots/roles, primary demotion and crypto failure passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+source+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
