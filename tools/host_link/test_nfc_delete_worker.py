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

"""Exercise NFC library mutation admission, cancellation and worker cleanup."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-nfc-delete-") as directory:
    p=Path(directory);(p/"freertos").mkdir()
    (p/"host_link_nfc_mutation.h").write_text("""
#include <stdint.h>
#include <stdbool.h>
#include "highboy_nfc_compat.h"
typedef struct {uint16_t command,length,capacity,out_length;const uint8_t *payload;uint8_t *out;} host_rf_request_t;
int host_rf_identified_snapshot(hb_nfc_card_data_t*,uint32_t*);
bool host_nfc_mutation_is_active(void);void host_nfc_mutation_stop(void);uint8_t host_nfc_mutation_handle(host_rf_request_t*);bool host_rf_is_active(void);
""")
    (p/"esp_log.h").write_text("#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (p/"led_control.h").write_text("void led_signal_info(void);void led_signal_warning(void);void led_signal_error(void);\n")
    (p/"sys_prio.h").write_text("#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n")
    (p/"freertos/FreeRTOS.h").write_text("#define pdPASS 1\n")
    (p/"freertos/task.h").write_text("int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned,void*,int);void vTaskDelete(void*);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};\nenum {SPI_ID_NFC_STORE_DELETE=0x11,SPI_ID_NFC_STORE_DELETE_STATUS,SPI_ID_NFC_STORE_DELETE_STOP,SPI_ID_NFC_ARCHIVE_RENAME,SPI_ID_NFC_ARCHIVE_DELETE,SPI_ID_NFC_ARCHIVE_COPY,SPI_ID_NFC_IDENTIFIED_SAVE};\n")
    (p/"nfc_library.h").write_text("""
#include <stdint.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 258
#define ESP_ERR_INVALID_STATE 259
#define NFC_STORE_MAX_ENTRIES 16
typedef struct {char name[32];int protocol;uint8_t uid[10],uid_len;} nfc_store_info_t;
int nfc_library_delete_file(const char*,bool*);int nfc_library_rename_file(const char*,const char*);int nfc_store_get_info(int,nfc_store_info_t*);int nfc_library_delete_card(const nfc_store_info_t*);const char *esp_err_to_name(int);
""")
    (p/"vfs_sdcard.h").write_text("#include <stdbool.h>\nbool vfs_sdcard_try_acquire(void);bool vfs_sdcard_is_mounted(void);void vfs_sdcard_release(void);\n")
    (p/"highboy_nfc_compat.h").write_text("""#pragma once
#include <stdint.h>
enum {HB_PROTO_ISO14443_3B=1,HB_PROTO_ISO14443_4B,HB_PROTO_FELICA,HB_PROTO_ISO15693,HB_PROTO_SLIX};
typedef struct {int protocol;struct {uint8_t uid[10],uid_len,atqa[2],sak;} iso14443a;
 struct {struct{uint8_t pupi[4];}iso14443b;struct{uint8_t idm[8];}felica;struct{uint8_t uid[8];}iso15693;}data;} hb_nfc_card_data_t;
""")
    (p/"nfc_store.h").write_text("""#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct {const char *name;int protocol;const uint8_t *uid;uint8_t uid_len,atqa[2],sak;const uint8_t *payload;size_t payload_len;} nfc_store_card_t;
int nfc_store_count_checked(int*);int nfc_store_save(const nfc_store_card_t*);
""")
    (p/"nfc_archive.h").write_text("""#pragma once
#include <stddef.h>
#define NFC_ARCHIVE_PATH_SIZE 192
#define NFC_ARCHIVE_DIRECTORY "/sdcard/nfc/dumps"
typedef struct {int loaded;} nfc_archive_t;
int nfc_archive_load(const char*,nfc_archive_t*);int nfc_archive_export(nfc_archive_t*,char*,size_t);void nfc_archive_free(nfc_archive_t*);
""")
    (p/"test.c").write_text(r"""
#include "host_link_nfc_mutation.h"
#include "nfc_library.h"
#include "spi_protocol.h"
#include "nfc_store.h"
#include "nfc_archive.h"
#include <assert.h>
#include <string.h>
int host_rf_identified_snapshot(hb_nfc_card_data_t*c,uint32_t*t){assert(0);return 1;}
int nfc_store_count_checked(int*c){assert(0);return 1;}
int nfc_store_save(const nfc_store_card_t*c){assert(0);return 1;}
int nfc_archive_load(const char*p,nfc_archive_t*a){assert(0);return 1;}
int nfc_archive_export(nfc_archive_t*a,char*p,size_t n){assert(0);return 1;}
void nfc_archive_free(nfc_archive_t*a){assert(0);}
static bool busy,held,mounted=true,task_fail,rf;
static int deletes,delete_error,read_error,infos,renames;
int nfc_library_delete_file(const char *name,bool *deleted){(void)name;(void)deleted;assert(0);return 1;}
int nfc_library_rename_file(const char *file,const char *stem){assert(held);assert(!strcmp(file,"card.nfc"));assert(!strcmp(stem,"new"));renames++;return delete_error;}
static void (*task)(void*);
bool host_rf_is_active(void){return rf;}
bool vfs_sdcard_try_acquire(void){if(busy)return false;assert(!held);held=true;return true;}
bool vfs_sdcard_is_mounted(void){assert(held);return mounted;}
void vfs_sdcard_release(void){assert(held);held=false;}
int xTaskCreatePinnedToCore(void(*fn)(void*),const char*n,unsigned size,void*arg,unsigned priority,void*out,int core){assert(held&&size==6144&&core==0);if(task_fail)return 0;task=fn;return 1;}
void vTaskDelete(void *p){}
void led_signal_info(void){infos++;}
void led_signal_warning(void){}
void led_signal_error(void){}
const char *esp_err_to_name(int e){return "fake";}
int nfc_store_get_info(int index,nfc_store_info_t*out){assert(index==0);memset(out,0,sizeof(*out));strcpy(out->name,"Card");out->protocol=6;out->uid_len=4;memcpy(out->uid,"ABCD",4);return read_error;}
int nfc_library_delete_card(const nfc_store_info_t*c){assert(held&&!strcmp(c->name,"Card")&&!memcmp(c->uid,"ABCD",4));deletes++;return delete_error;}
int main(void){
 uint8_t record[50]={0},out[7];uint32_t ticket;
 memcpy(record+1,"Card",4);record[33]=6;record[34]=4;memcpy(record+35,"ABCD",4);
 host_rf_request_t r={.command=0x11,.payload=record,.length=50,.out=out,.capacity=7};
 rf=true;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_BUSY);rf=false;
 busy=true;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_BUSY&&!host_nfc_mutation_is_active());busy=false;
 mounted=false;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_ERROR&&!held);mounted=true;
 record[35]='Z';assert(host_nfc_mutation_handle(&r)==SPI_STATUS_ERROR&&!held);record[35]='A';
 read_error=1;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_ERROR&&!held);read_error=0;
 task_fail=true;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_ERROR&&!held);task_fail=false;
 assert(host_nfc_mutation_handle(&r)==0&&r.out_length==4&&held);memcpy(&ticket,out,4);
 assert(host_nfc_mutation_handle(&r)==SPI_STATUS_BUSY);
 r.command=0x12;r.payload=(void*)&ticket;r.length=4;r.capacity=5;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_INVALID_ARG);r.capacity=6;
 ticket++;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_INVALID_ARG);ticket--;
 task(NULL);assert(!held&&!host_nfc_mutation_is_active()&&deletes==1&&infos==1);
 out[6]=0xAA;assert(host_nfc_mutation_handle(&r)==0&&r.out_length==6&&out[6]==0xAA&&!out[0]);
 r.command=0x11;r.payload=record;r.length=50;assert(host_nfc_mutation_handle(&r)==0);memcpy(&ticket,out,4);
 r.command=0x13;r.payload=NULL;r.length=0;assert(host_nfc_mutation_handle(&r)==0&&out[0]&&out[1]);task(NULL);assert(deletes==1&&!held);
 r.command=0x11;r.payload=record;r.length=50;assert(host_nfc_mutation_handle(&r)==0);memcpy(&ticket,out,4);delete_error=123;task(NULL);
 r.command=0x12;r.payload=(void*)&ticket;r.length=4;assert(host_nfc_mutation_handle(&r)==0&&!out[0]);int32_t error;memcpy(&error,out+2,4);assert(error==123&&infos==1);
 uint8_t rename_request[]={8,3,'c','a','r','d','.','n','f','c','n','e','w'};
 r.command=0x14;r.payload=rename_request;r.length=sizeof(rename_request);r.capacity=6;delete_error=0;
 assert(host_nfc_mutation_handle(&r)==0&&held);memcpy(&ticket,out,4);
 assert(host_nfc_mutation_handle(&r)==SPI_STATUS_BUSY);task(NULL);assert(renames==1&&!held);
 r.command=0x12;r.payload=(void*)&ticket;r.length=4;assert(host_nfc_mutation_handle(&r)==0&&!out[0]);memcpy(&error,out+2,4);assert(error==0);
 r.command=0x14;r.payload=rename_request;r.length=sizeof(rename_request);assert(host_nfc_mutation_handle(&r)==0);host_nfc_mutation_stop();task(NULL);assert(renames==1&&!held);
 rename_request[0]=127;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_INVALID_ARG&&!held);rename_request[0]=8;
 rename_request[2]='/';assert(host_nfc_mutation_handle(&r)==SPI_STATUS_INVALID_ARG&&!held);rename_request[2]='c';
 task_fail=true;assert(host_nfc_mutation_handle(&r)==SPI_STATUS_ERROR&&!held&&!host_nfc_mutation_is_active());

}
""")
    notice = (ROOT / "firmware_p4/components/Service/host_link/host_link_rf.c").read_text().split("#include")[0]
    for fixture in p.rglob("*"):
        if fixture.suffix in (".c", ".h"):
            fixture.write_text(notice + fixture.read_text())
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),str(SRC/"host_link_nfc_mutation.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("NFC mutation worker: deletion identity, rename, shared contention, tickets, cancellation and lease cleanup passed.")
