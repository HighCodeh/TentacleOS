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


"""Check saved NFC-V identity validation, PSRAM lifetime and publication."""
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
#define HB_PROTO_SLIX 11
#define NFC_V_DUMP_HEADER_SIZE 7
#define NFC_V_DUMP_VERSION 1
#define NFC_V_BYTE_BITS 8
#define ISO15693_LISTENER_BLOCKS 256
#define ISO15693_LISTENER_BLOCK_BYTES 32
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
typedef struct {uint8_t uid[8],block_size,dsfid,afi,ic_ref,memory[8192];uint16_t block_count;bool is_slix,is_read_only;} iso15693_listener_card_t;
typedef struct {char name[32];int protocol;uint8_t uid[10],uid_len,atqa[2],sak;size_t payload_len;uint8_t payload[2048];} nfc_store_entry_t;
typedef nfc_store_entry_t nfc_store_info_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static nfc_store_info_t s_v_expected;
static nfc_store_entry_t stored;
static iso15693_listener_card_t s_v_card;
static uint8_t s_v_index=2;
static bool s_has_v,cancelled,allocation_fail,s_v_result_valid;
static int load_error,allocations,frees;
static void *heap_caps_calloc(size_t count,size_t size,unsigned caps){
 assert(count==1&&size==sizeof(nfc_store_entry_t)&&caps==3);
 if(allocation_fail)return NULL;++allocations;return calloc(count,size);
}
static void test_free(void *ptr){for(size_t i=0;i<sizeof(stored);i++)assert(((uint8_t*)ptr)[i]==0);++frees;free(ptr);}
#define free test_free
static int nfc_store_load(uint8_t index,nfc_store_entry_t *out){assert(index==2);*out=stored;return load_error;}
static bool cancel_requested(void){return cancelled;}
#define strlcpy test_strlcpy
static void test_strlcpy(char *out,const char *text,size_t size){snprintf(out,size,"%s",text);}
static void add_line(nfc_protocol_result_t *result,const char *format,...){(void)result;(void)format;}
/* PRODUCTION */
int main(void){
 for(unsigned mode=0;mode<13;mode++){
  stored=(nfc_store_entry_t){.name="Saved",.protocol=11,.uid={1,2,3,4,5,6,7,8},.uid_len=8,.payload_len=23,.payload={1,4,0,4,1,2,3,0xAB}};
  s_v_expected=stored;s_has_v=true;s_v_result_valid=true;memset(&s_v_card,0x5a,sizeof(s_v_card));
  allocation_fail=mode==1;load_error=mode==2?7:0;cancelled=mode==3;allocations=frees=0;
  if(mode==4)stored.payload[0]=9;
  if(mode==5)stored.uid[0]++;
  if(mode==6)stored.name[0]='X';
  if(mode==7)stored.uid_len=255;
  if(mode==8)stored.payload_len=2049;
  if(mode==9)stored.payload[1]=0;
  if(mode==10)stored.payload[3]=33;
  if(mode==11)stored.protocol=12;
  if(mode==12)stored.atqa[0]=1;
  nfc_protocol_result_t result={0};int error=load_v_saved(&result);
  assert(allocations==frees&&!s_v_result_valid);
  if(!mode){assert(error==0&&s_has_v&&s_v_card.is_read_only&&s_v_card.is_slix);assert(s_v_card.memory[0]==0xAB&&s_v_card.block_count==4&&s_v_card.block_size==4);}
  else{iso15693_listener_card_t zero={0};assert(error!=0&&!s_has_v&&!memcmp(&zero,&s_v_card,sizeof(zero)));}
 }
 return 0;
}
"""
def main():
    code=fixture.replace('/* PRODUCTION */',extract(SOURCE.read_text(),'static esp_err_t load_v_saved('))
    with tempfile.TemporaryDirectory(prefix='texkom-load-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Saved NFC-V identity, failed allocation/load/geometry, cancellation and PSRAM cleanup passed')
if __name__=='__main__':main()
