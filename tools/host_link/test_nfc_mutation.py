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


"""Run the production NFC library mutation adapter with checked storage/task stubs."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_nfc_mutation.c").read_text()
production = re.sub(r'^#include .+\n', '', source, flags=re.M)
fixture = r"""
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>
typedef int esp_err_t;
typedef struct {uint8_t uid[10],uid_len;int protocol;char name[32];} nfc_store_info_t;
typedef struct {uint16_t command;const uint8_t *payload;size_t length;uint8_t *out;size_t capacity,out_length;} host_rf_request_t;
enum {HB_PROTO_ISO14443_3B=1,HB_PROTO_ISO14443_4B,HB_PROTO_FELICA,HB_PROTO_ISO15693,HB_PROTO_SLIX};
typedef struct {int protocol;struct {uint8_t uid[10],uid_len,atqa[2],sak;} iso14443a;
 struct {struct{uint8_t pupi[4];}iso14443b;struct{uint8_t idm[8];}felica;struct{uint8_t uid[8];}iso15693;}data;} hb_nfc_card_data_t;
static hb_nfc_card_data_t identified={.protocol=0,.iso14443a={.uid={1,2,3,4},.uid_len=4}};
static uint32_t capture_ticket=42;
static int snapshot_error,count_error,info_error,save_error,saves;
static bool same_name,same_identity;
static int host_rf_identified_snapshot(hb_nfc_card_data_t *out,uint32_t *ticket){*out=identified;*ticket=capture_ticket;return snapshot_error;}
static int nfc_store_count_checked(int *out){*out=same_name?1:0;return count_error;}
typedef struct {const char *name;int protocol;const uint8_t *uid;uint8_t uid_len,atqa[2],sak;const uint8_t *payload;size_t payload_len;} nfc_store_card_t;
static int nfc_store_save(const nfc_store_card_t *card){assert(!strcmp(card->name,"Test"));assert(card->uid[0]==1&&card->uid_len==4);assert(card->payload_len==sizeof(hb_nfc_card_data_t));assert(((const hb_nfc_card_data_t*)card->payload)->iso14443a.uid[0]==1);saves++;return save_error;}
#define SPI_ID_NFC_IDENTIFIED_SAVE 0x1217
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_ARG 3
#define NFC_ARCHIVE_PATH_SIZE 192
#define NFC_ARCHIVE_DIRECTORY "/sdcard/nfc/dumps"
typedef struct {int loaded;} nfc_archive_t;
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_NFC_STORE_DELETE 0x1211
#define SPI_ID_NFC_STORE_DELETE_STATUS 0x1212
#define SPI_ID_NFC_STORE_DELETE_STOP 0x1213
#define SPI_ID_NFC_ARCHIVE_RENAME 0x1214
#define SPI_ID_NFC_ARCHIVE_DELETE 0x1215
#define SPI_ID_NFC_ARCHIVE_COPY 0x1216
#define NFC_STORE_MAX_ENTRIES 64
#define SYS_PRIO_SERVICE_LO 2
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) test_log(tag,__VA_ARGS__)
static void test_log(const char *tag,const char *format,...){(void)tag;(void)format;}
#define ESP_LOGE(tag,...) ((void)(tag))
static bool busy,mounted=true,acquire=true,create=true;
static int leases,calls,task_done,result;
static void (*task)(void*);
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static const char *esp_err_to_name(int e){(void)e;return "error";}
static bool host_rf_is_active(void){return busy;}
static bool vfs_sdcard_try_acquire(void){if(acquire)leases++;return acquire;}
static void vfs_sdcard_release(void){assert(leases==1);leases--;}
static bool vfs_sdcard_is_mounted(void){return mounted;}
static int nfc_store_get_info(int i,nfc_store_info_t *out){(void)i;memset(out,0,sizeof(*out));
 if(same_name){strcpy(out->name,"Test");out->protocol=0;out->uid_len=4;memcpy(out->uid,identified.iso14443a.uid,4);if(!same_identity)out->uid[0]=99;return info_error;}return 2;}
static int nfc_library_delete_card(const nfc_store_info_t *c){(void)c;assert(0);return 2;}
static int nfc_library_rename_file(const char *a,const char *b){(void)a;(void)b;assert(0);return 2;}
static int nfc_library_delete_file(const char *name,bool *deleted){assert(leases==1);assert(!strcmp(name,"test.nfc"));calls++;*deleted=result==0;return result;}
static void vTaskDelete(void *p){(void)p;task_done++;}
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core){
 (void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;task=fn;return create?pdPASS:0;
}
static int archive_loads,archive_exports,archive_frees,archive_error;
static bool cancel_during_export;
void host_nfc_mutation_stop(void);
static int nfc_archive_load(const char *path,nfc_archive_t *archive){
 assert(leases==1);assert(!strcmp(path,"/sdcard/nfc/dumps/test.nfc"));archive_loads++;archive->loaded=1;return archive_error;
}
static int nfc_archive_export(nfc_archive_t *archive,char *path,size_t capacity){
 assert(leases==1&&archive->loaded==1&&capacity==192);(void)path;archive_exports++;if(cancel_during_export)host_nfc_mutation_stop();return result;
}
static void nfc_archive_free(nfc_archive_t *archive){archive->loaded=0;archive_frees++;}
/* PRODUCTION */
int main(void){
 uint8_t payload[]={8,'t','e','s','t','.','n','f','c'},out[16];
 host_rf_request_t req={.command=SPI_ID_NFC_ARCHIVE_DELETE,.payload=payload,.length=sizeof(payload),.out=out,.capacity=sizeof(out)};
 busy=true;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_BUSY);assert(!leases);busy=false;
 acquire=false;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_BUSY);acquire=true;
 create=false;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_ERROR);assert(!leases&&!host_nfc_mutation_is_active());create=true;
 for(int mode=0;mode<3;mode++){
  result=mode==1?77:0;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_OK);assert(leases==1&&req.out_length==4);
  uint8_t ticket[4];memcpy(ticket,out,4);
  assert(host_nfc_mutation_handle(&req)==SPI_STATUS_BUSY);
  if(mode==2)host_nfc_mutation_stop();
  int before=calls;task(NULL);assert(!leases&&!host_nfc_mutation_is_active());assert(calls==before+(mode!=2));
  host_rf_request_t status={.command=SPI_ID_NFC_STORE_DELETE_STATUS,.payload=ticket,.length=4,.out=out,.capacity=sizeof(out)};
  assert(host_nfc_mutation_handle(&status)==SPI_STATUS_OK);assert(out[0]==0);
  int32_t error;memcpy(&error,out+2,4);assert(error==(mode==2?ESP_ERR_INVALID_STATE:result));
  ticket[0]++;assert(host_nfc_mutation_handle(&status)==SPI_STATUS_INVALID_ARG);
 }
 assert(task_done==3);
 req.command=SPI_ID_NFC_ARCHIVE_COPY;
 for(int mode=0;mode<4;mode++){
  archive_error=mode==1?77:0;result=mode==2?88:0;
  assert(host_nfc_mutation_handle(&req)==SPI_STATUS_OK);int before=archive_exports;
  if(mode==3)host_nfc_mutation_stop();task(NULL);
  assert(!leases&&!host_nfc_mutation_is_active());
  assert(archive_exports==before+(mode==0||mode==2));
  assert(atomic_load(&s_error)==(mode==3?ESP_ERR_INVALID_STATE:archive_error?archive_error:result));
 }
 assert(archive_loads==3&&archive_frees==3);
 archive_error=result=0;cancel_during_export=true;
 assert(host_nfc_mutation_handle(&req)==SPI_STATUS_OK);uint8_t copy_ticket[4];memcpy(copy_ticket,out,4);task(NULL);
 host_rf_request_t copied={.command=SPI_ID_NFC_STORE_DELETE_STATUS,.payload=copy_ticket,.length=4,.out=out,.capacity=sizeof(out)};
 assert(host_nfc_mutation_handle(&copied)==SPI_STATUS_OK);assert(out[0]==0&&out[1]==0);


 payload[0]=7;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);payload[0]=8;
 payload[1]='/';assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);assert(!leases);payload[1]='t';
 payload[2]=0;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);payload[2]='e';
 mounted=false;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);assert(!leases&&!host_nfc_mutation_is_active());
 mounted=true;cancel_during_export=false;
 uint8_t save_request[]={42,0,0,0,4,'T','e','s','t'};
 req.command=SPI_ID_NFC_IDENTIFIED_SAVE;req.payload=save_request;req.length=sizeof(save_request);
 save_request[0]=41;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);assert(!leases);save_request[0]=42;
 save_request[5]='/';assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);save_request[5]='T';
 snapshot_error=9;assert(host_nfc_mutation_handle(&req)==SPI_STATUS_INVALID_ARG);snapshot_error=0;
 for(int mode=0;mode<7;mode++){
  same_name=mode==1||mode==2;same_identity=mode==1;count_error=mode==3?77:0;save_error=mode==4?88:0;
  create=mode!=5;int before=saves;
  assert(host_nfc_mutation_handle(&req)==(create?SPI_STATUS_OK:SPI_STATUS_ERROR));
  if(create){if(mode==6)host_nfc_mutation_stop();task(NULL);}
  assert(!leases&&!host_nfc_mutation_is_active());
  assert(saves==before+(mode==0||mode==4));
  if(mode==0||mode==1)assert(atomic_load(&s_error)==0);
  if(mode==2||mode==6)assert(atomic_load(&s_error)==ESP_ERR_INVALID_STATE);
  if(mode==3)assert(atomic_load(&s_error)==77);
  if(mode==4)assert(atomic_load(&s_error)==88);
 }
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="nfc-mutation-") as directory:
    path = Path(directory)
    (path / "test.c").write_text(fixture.replace("/* PRODUCTION */", production))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
print("NFC archive mutation tests passed")
