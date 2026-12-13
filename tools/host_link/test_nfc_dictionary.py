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

"""Execute the dictionary adapter with bounded storage/task doubles."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_nfc_dictionary.c'
production='\n'.join(line for line in source.read_text().splitlines() if not line.startswith('#include'))
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef struct {uint16_t command;const uint8_t *payload;uint16_t length;uint8_t *out;uint16_t capacity,out_length;} host_rf_request_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_SIZE 3
#define ESP_ERR_NO_MEM 4
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_BUSY 3
#define SPI_ID_NFC_DICT_START 0x48
#define SPI_ID_NFC_DICT_STATUS 0x49
#define SPI_ID_NFC_DICT_STOP 0x4a
#define SPI_ID_NFC_DICT_PAGE 0x4b
#define SPI_ID_NFC_DICT_ADD 0x4c
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define pdMS_TO_TICKS(n) (n)
#define MF_KEY_DICT_MAX_KEYS 384
#define HB_NFC_OK 0
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
static bool idle=true,alloc_fail,task_fail,storage=true,add_fail;
static int leases,storage_leases,count=20,releases;
static void (*task)(void*);
static void *heap_caps_calloc(size_t n,size_t size,int caps){assert(caps==3);return alloc_fail?NULL:calloc(n,size);}
static bool host_link_operations_are_idle(void){return idle;}
static int power_manager_no_sleep_acquire(void){leases++;return 0;}
static int power_manager_no_sleep_release(void){releases++;leases--;return 0;}
static bool vfs_sdcard_try_acquire(void){if(!storage)return false;storage_leases++;return true;}
static void vfs_sdcard_release(void){storage_leases--;}
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core){(void)name;assert(stack==6144&&arg==NULL&&priority==4&&handle==NULL&&core==0);task=fn;return !task_fail;}
static void vTaskDelete(void *arg){assert(!arg);}
static void vTaskDelay(int n){assert(n==100);}
static void mf_key_dict_init(void){}
static int mf_key_dict_count(void){return count;}
static bool mf_key_dict_contains(const uint8_t *key){return key[0]==0;}
static int mf_key_dict_add(const uint8_t *key){if(add_fail)return 1;if(key[0])count++;return 0;}
static void mf_key_dict_get(int index,uint8_t *out){memset(out,index,6);}
"""
main=r"""
int main(void){
 uint8_t out[104],payload[10]={0};host_rf_request_t req={.command=0x48,.out=out,.capacity=104};
 idle=false;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_BUSY);idle=true;
 alloc_fail=true;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_ERROR);alloc_fail=false;
 task_fail=true;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_ERROR&&!host_nfc_dictionary_is_active());task_fail=false;
 assert(host_nfc_dictionary_handle(&req)==0&&host_nfc_dictionary_is_active());memcpy(payload,out,4);
 req.command=0x4b;req.payload=payload;req.length=6;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_BUSY);
 task(NULL);assert(!leases&&!storage_leases);
 assert(host_nfc_dictionary_handle(&req)==0&&req.out_length==104&&out[6]==16&&out[8]==0&&out[103]==15);
 payload[4]=16;assert(host_nfc_dictionary_handle(&req)==0&&req.out_length==32&&out[6]==4&&out[8]==16);
 payload[4]=21;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_INVALID_ARG);
 req.command=0x4c;req.length=10;payload[4]=1;assert(host_nfc_dictionary_handle(&req)==0);task(NULL);assert(count==21);
 req.command=0x49;req.length=4;assert(host_nfc_dictionary_handle(&req)==0&&out[6]==21);
 payload[0]^=1;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_INVALID_ARG);payload[0]^=1;
 req.command=0x4a;assert(host_nfc_dictionary_handle(&req)==0&&out[0]==0&&!host_nfc_dictionary_is_active());
 req.command=0x48;req.length=0;assert(host_nfc_dictionary_handle(&req)==0);memcpy(payload,out,4);host_nfc_dictionary_stop();assert(host_nfc_dictionary_is_active());task(NULL);host_nfc_dictionary_stop();assert(!host_nfc_dictionary_is_active()&&!leases&&!storage_leases);
 storage=false;req.command=0x48;req.length=0;assert(host_nfc_dictionary_handle(&req)==0);memcpy(payload,out,4);task(NULL);req.command=0x4c;req.length=10;assert(host_nfc_dictionary_handle(&req)==SPI_STATUS_INVALID_ARG);host_nfc_dictionary_stop();
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+production+main)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('Dictionary allocation, paging, add, stale tickets, failed load and retirement passed')
