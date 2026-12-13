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


"""Fault injection for the production Classic capture acquisition helper."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Applications/nfc/nfc_protocol_service.c").read_text()
production = "\n".join(extract(source, signature) for signature in (
    "static bool classic_capture_cancel(",
    "static void classic_capture_progress(",
    "static hb_nfc_err_t read_classic_capture(",
    "esp_err_t nfc_protocol_service_classic_page_owned(",
))
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
typedef int esp_err_t,hb_nfc_err_t;
#define HB_NFC_OK 0
#define ESP_OK 0
#define ESP_ERR_NO_MEM 1
#define ESP_ERR_INVALID_ARG 8
#define ESP_ERR_INVALID_STATE 9
#define NFC_PROTOCOL_OP_CLASSIC_READ 47
#define NFC_PROTOCOL_OP_CLASSIC_SAVE 48
#define NFC_MFC_DUMP_PAGE_BLOCKS 4
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_8BIT 4
#define RF_FRONTEND_NFC_13MHZ 1
#define CLASSIC_CAPTURE_SETTLE_MS 100
#define CLASSIC_CAPTURE_CLEANUP_MS 20
#define ESP_LOGE(...) ((void)0)
#define pdMS_TO_TICKS(ms) (ms)
static int s_mux,locked,stage,power,reserved,field,read_calls;
static bool initialized,cancelled;
#define portENTER_CRITICAL(m) do {(void)(m);assert(!locked);locked=1;} while(0)
#define portEXIT_CRITICAL(m) do {(void)(m);assert(locked);locked=0;} while(0)
typedef struct {int value;} nfc_iso14443a_data_t;
typedef struct {int blocks_read,total_blocks,sectors_complete,sector_count,keys_a_found,keys_b_found;} nfc_mfc_dump_result_t;
typedef struct {int sector,sector_count,blocks_read,total_blocks,keys_found;} nfc_mfc_dump_progress_t;
typedef struct {bool(*cancel)(void*);void(*progress)(const nfc_mfc_dump_progress_t*,void*);void *context;} nfc_mfc_dump_callbacks_t;
typedef struct {nfc_iso14443a_data_t card;nfc_mfc_dump_result_t dump;} nfc_protocol_classic_capture_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static struct {nfc_protocol_result_t result;bool running;int operation;} s_status;
static const void *s_owner;
static nfc_protocol_classic_capture_t *s_classic_capture;
static void add_line(nfc_protocol_result_t *r,const char *fmt,...) {(void)r;(void)fmt;}
static bool cancel_requested(void) {return cancelled;}
static void *heap_caps_calloc(size_t n,size_t size,int caps) {assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));return stage==1?NULL:calloc(n,size);}
static void *heap_caps_malloc(size_t size,int caps) {assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));return stage==1?NULL:malloc(size);}
static int nfc_mfc_dump_format_page(const nfc_mfc_dump_result_t *dump,size_t page,char *out,size_t capacity) {
 assert(!locked&&dump!=&s_classic_capture->dump);
 if(page>=16)return ESP_ERR_INVALID_ARG;
 assert(dump->total_blocks==64&&capacity>=3);strcpy(out,"OK");return 0;
}
static int rf_frontend_reserve(int mode) {assert(mode==1&&!reserved);if(stage==2)return 2;reserved=1;return 0;}
static int rf_frontend_unreserve(int mode) {assert(mode==1&&reserved&&!field&&!initialized);reserved=0;return 0;}
static int power_manager_no_sleep_acquire(void) {assert(!power);if(stage==3)return 3;power=1;return 0;}
static int power_manager_no_sleep_release(void) {assert(power&&!field&&!reserved);power=0;return 0;}
static int nfc_poller_start(void) {assert(reserved&&power&&!field);if(stage==4)return 4;field=1;return 0;}
static void nfc_poller_stop(void) {assert(field);field=0;}
static int select_type_a(nfc_iso14443a_data_t *card) {assert(field&&power&&reserved);card->value=7;if(stage==5)return 5;if(stage==6)cancelled=true;return 0;}
static void vTaskDelay(int ms) {assert(ms>0&&power);}
static void highboy_nfc_deinit(void) {assert(reserved&&!field);initialized=false;}
static bool highboy_nfc_is_initialized(void) {return initialized;}
static int nfc_mfc_dump_read(nfc_iso14443a_data_t *card,const nfc_mfc_dump_callbacks_t *cb,nfc_mfc_dump_result_t *dump) {
 assert(card->value==7&&reserved&&power&&!field);read_calls++;
 assert(!cb->cancel(cb->context));
 const nfc_mfc_dump_progress_t progress={.sector=0,.sector_count=16,.blocks_read=1,.total_blocks=64,.keys_found=1};
 cb->progress(&progress,cb->context);
 assert(strcmp(s_status.result.heading,"Reading Classic")==0);
 dump->total_blocks=64;dump->blocks_read=stage==7?1:64;dump->sector_count=16;
 return stage==7?7:0;
}
/* PRODUCTION */
int main(void) {
 for(stage=0;stage<=7;stage++) {
  initialized=true;cancelled=false;read_calls=0;
  nfc_protocol_result_t result={0};
  int error=read_classic_capture(&result);
  assert(error==(stage==6?0:stage));
  assert(!power&&!reserved&&!field&&!locked);
  assert(read_calls==(stage==0||stage==7));
  if(stage==1)assert(!s_classic_capture);
  else assert(s_classic_capture);
  if(stage==7)assert(s_classic_capture->dump.blocks_read==1);
  free(s_classic_capture);s_classic_capture=NULL;
 }
 int owner=0,other=0;char text[32];size_t pages=99;
 stage=0;s_owner=&owner;s_status.operation=NFC_PROTOCOL_OP_CLASSIC_READ;
 s_classic_capture=calloc(1,sizeof(*s_classic_capture));assert(s_classic_capture);
 s_classic_capture->dump.total_blocks=64;
 assert(nfc_protocol_service_classic_page_owned(NULL,0,text,sizeof(text),&pages)==ESP_ERR_INVALID_ARG);
 assert(nfc_protocol_service_classic_page_owned(&other,0,text,sizeof(text),&pages)==ESP_ERR_INVALID_STATE);
 assert(!pages&&!text[0]);
 s_status.running=true;
 assert(nfc_protocol_service_classic_page_owned(&owner,0,text,sizeof(text),&pages)==ESP_ERR_INVALID_STATE);
 s_status.running=false;
 assert(nfc_protocol_service_classic_page_owned(&owner,15,text,sizeof(text),&pages)==0);
 assert(pages==16&&!strcmp(text,"OK"));
 assert(nfc_protocol_service_classic_page_owned(&owner,16,text,sizeof(text),&pages)==ESP_ERR_INVALID_ARG&&!pages);
 stage=1;
 assert(nfc_protocol_service_classic_page_owned(&owner,0,text,sizeof(text),&pages)==ESP_ERR_NO_MEM&&!pages);
 assert(s_classic_capture->dump.total_blocks==64);
 free(s_classic_capture);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="classic-capture-") as temp:
    path = Path(temp)
    (path / "test.c").write_text(fixture.replace("/* PRODUCTION */", production))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
print("Classic capture acquisition fault tests passed")
