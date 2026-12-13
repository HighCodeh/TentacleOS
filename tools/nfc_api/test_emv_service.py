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


"""Exercise EMV admission and copied-result ownership with sanitizers."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/nfc_emv/nfc_emv_service.c").read_text()
production = "\n".join(extract(source, name) for name in [
    "esp_err_t nfc_emv_service_start(", "esp_err_t nfc_emv_service_cancel(",
    "bool nfc_emv_service_is_active(", "esp_err_t nfc_emv_service_status(",
    "esp_err_t nfc_emv_service_card("])
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_SIZE 3
#define ESP_ERR_NO_MEM 4
#define NFC_ARCHIVE_PATH_SIZE 160
#define NFC_ARCHIVE_DIRECTORY "/sdcard/nfc/dumps"
#define NFC_EMV_SERVICE_MAX_APPS 8
#define NFC_EMV_STAGE_INIT 1
#define EMV_TASK_STACK 8192
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define ESP_LOGE(...) ((void)0)
static void led_signal_error(void) {}
#define portENTER_CRITICAL(p) do {assert(!locked);locked=true;}while(0)
#define portEXIT_CRITICAL(p) do {assert(locked);locked=false;}while(0)
typedef struct {int err,failed_stage;size_t app_count;} nfc_emv_service_result_t;
typedef struct {bool running,cancelled;int stage;nfc_emv_service_result_t result;} nfc_emv_service_status_t;
typedef struct {uint8_t value[100];} nfc_emv_card_t;
static bool locked,s_is_running,s_cancel,create_ok=true,finish_early;
static int s_stage,creates;
static const void *s_owner;
static nfc_emv_service_result_t s_result;
static nfc_emv_card_t s_cards[8];
static char s_load_path[160];
static void scan_task(void *arg){(void)arg;}
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core){
 (void)name;assert(fn==scan_task&&stack==8192&&arg==NULL&&priority==5&&core==0);
 assert(!locked&&s_is_running&&s_owner&&handle==NULL);creates++;
 if(finish_early)s_is_running=false;
 return create_ok;
}
"""
checks = r"""
int main(void){
 int owner=0,other=0;nfc_emv_service_status_t status;nfc_emv_card_t card;
 assert(nfc_emv_service_start(NULL,NULL)==ESP_ERR_INVALID_ARG);
 const char *invalid[]={"", "../x.nfc", "x/y.nfc", "x\\y.nfc", "x\n.nfc"};
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++)assert(nfc_emv_service_start(&owner,invalid[i])==ESP_ERR_INVALID_ARG);
 char long_name[180];memset(long_name,'x',179);long_name[179]=0;
 assert(nfc_emv_service_start(&owner,long_name)==ESP_ERR_INVALID_SIZE);assert(creates==0);
 create_ok=false;assert(nfc_emv_service_start(&owner,NULL)==ESP_ERR_NO_MEM);assert(!s_is_running);
 assert(nfc_emv_service_status(&owner,&status)==ESP_OK&&status.result.err==ESP_ERR_NO_MEM);
 create_ok=true;assert(nfc_emv_service_start(&owner,"test.nfc")==ESP_OK);
 assert(!strcmp(s_load_path,"/sdcard/nfc/dumps/test.nfc"));
 assert(nfc_emv_service_start(&other,NULL)==ESP_ERR_INVALID_STATE);
 assert(nfc_emv_service_is_active(&owner)&&!nfc_emv_service_is_active(&other));
 assert(nfc_emv_service_cancel(&other)==ESP_ERR_INVALID_STATE&&!s_cancel);
 memset(&status,0xff,sizeof(status));assert(nfc_emv_service_status(&other,&status)==ESP_ERR_INVALID_STATE);assert(!status.running&&!status.result.app_count);
 assert(nfc_emv_service_card(&owner,0,&card)==ESP_ERR_INVALID_STATE);
 assert(nfc_emv_service_cancel(&owner)==ESP_OK&&s_cancel&&s_is_running);
 s_is_running=false;s_result.app_count=1;s_cards[0].value[0]=42;
 assert(nfc_emv_service_card(&other,0,&card)==ESP_ERR_INVALID_STATE);
 assert(nfc_emv_service_card(&owner,1,&card)==ESP_ERR_INVALID_STATE);
 assert(nfc_emv_service_card(&owner,8,&card)==ESP_ERR_INVALID_ARG);
 assert(nfc_emv_service_card(&owner,0,&card)==ESP_OK&&card.value[0]==42);
 card.value[0]=9;assert(s_cards[0].value[0]==42);
 finish_early=true;assert(nfc_emv_service_start(&other,NULL)==ESP_OK);assert(!s_is_running);
 assert(!s_load_path[0]&&!s_result.app_count&&!s_cancel);
 assert(nfc_emv_service_status(&owner,&status)==ESP_ERR_INVALID_STATE);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "test.c").write_text(fixture + production + checks)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(path / "test.c"),
                    "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("EMV service owner admission, cancellation and result isolation passed")
