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


"""Check saved Texkom identity validation, PSRAM lifetime and publication."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/'firmware_p4/components/Applications/nfc/nfc_protocol_service.c'
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_RESPONSE 3
#define HB_PROTO_TEXKOM 12
#define TEXKOM_FRAME_SIZE 8
#define TEXKOM_MAX_GAPS 16
#define TEXKOM_TYPE_COUNT 3
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
typedef struct {uint8_t frame[8];unsigned type;} texkom_data_t;
typedef struct {char name[32];int protocol;uint8_t uid[10],uid_len,atqa[2],sak;size_t payload_len;uint8_t payload[2048];} nfc_store_entry_t;
typedef nfc_store_entry_t nfc_store_info_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static nfc_store_info_t s_texkom_expected;
static nfc_store_entry_t stored;
static texkom_data_t s_texkom_last;
static uint8_t s_texkom_index=2;
static bool s_has_texkom,cancelled,allocation_fail,encode_fail;
static int load_error,allocations,frees;
static void *heap_caps_calloc(size_t count,size_t size,unsigned caps){
 assert(count==1&&size==sizeof(nfc_store_entry_t)&&caps==3);
 if(allocation_fail)return NULL;++allocations;return calloc(count,size);
}
static void test_free(void *ptr){for(size_t i=0;i<sizeof(stored);i++)assert(((uint8_t*)ptr)[i]==0);++frees;free(ptr);}
#define free test_free
static int nfc_store_load(uint8_t index,nfc_store_entry_t *out){assert(index==2);*out=stored;return load_error;}
static int texkom_encode(const texkom_data_t *data,uint16_t *cycles,size_t *count){(void)cycles;assert(*count==17);return !encode_fail&&data->type==1?0:3;}
static bool cancel_requested(void){return cancelled;}
#define strlcpy test_strlcpy
static void test_strlcpy(char *out,const char *text,size_t size){snprintf(out,size,"%s",text);}
static void add_line(nfc_protocol_result_t *result,const char *format,...){(void)result;(void)format;}
/* PRODUCTION */
int main(void){
 for(unsigned mode=0;mode<11;mode++){
  stored=(nfc_store_entry_t){.name="Saved",.protocol=12,.uid={1,2,3,4},.uid_len=4,.payload_len=8,.payload={1,2,3}};
  s_texkom_expected=stored;s_has_texkom=true;memset(&s_texkom_last,0x5a,sizeof(s_texkom_last));
  allocation_fail=mode==1;load_error=mode==2?7:0;cancelled=mode==3;encode_fail=mode==4;allocations=frees=0;
  if(mode==5)stored.uid[0]++;
  if(mode==6)stored.name[0]='X';
  if(mode==7)stored.uid_len=255;
  if(mode==8)stored.payload_len=7;
  if(mode==9)stored.protocol=1;
  if(mode==10)stored.sak=4;
  nfc_protocol_result_t result={0};int error=load_texkom(&result);
  assert(allocations==frees);
  if(mode==0){assert(error==0&&s_has_texkom&&s_texkom_last.frame[0]==1&&s_texkom_last.type==1);}
  else{assert(error!=0&&!s_has_texkom);for(size_t i=0;i<sizeof(s_texkom_last);i++)assert(((uint8_t*)&s_texkom_last)[i]==0);}
 }
 return 0;
}
"""
def main():
    code=fixture.replace('/* PRODUCTION */',extract(SOURCE.read_text(),'static esp_err_t load_texkom('))
    with tempfile.TemporaryDirectory(prefix='texkom-load-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Saved Texkom identity, failed allocation/load/encoding, cancellation and PSRAM cleanup passed')
if __name__=='__main__':main()
