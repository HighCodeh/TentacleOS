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


"""Check APDU worker admission and owner-scoped asynchronous cancellation."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/nfc/nfc_apdu_lab.c"


def main():
    source = SOURCE.read_text()
    names = ["hb_nfc_err_t nfc_apdu_lab_start_owned(",
             "esp_err_t nfc_apdu_lab_request_stop_owned(",
             "bool nfc_apdu_lab_is_active_owned(",
             "void nfc_apdu_lab_stop(",
             "hb_nfc_err_t nfc_apdu_lab_submit_owned(",
             "esp_err_t nfc_apdu_lab_status_owned(",
             "bool nfc_apdu_lab_history_owned(",
             "esp_err_t nfc_apdu_lab_clear_history_owned("]
    production = "\n".join(extract(source, name) for name in names)
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int hb_nfc_err_t;
typedef int esp_err_t;
#define HB_NFC_OK 0
#define HB_NFC_ERR_PARAM 1
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NO_MEM 3
#define ESP_ERR_INVALID_ARG 4
#define ESP_ERR_TIMEOUT 5
#define ESP_ERR_NOT_SUPPORTED 6
#define NFC_APDU_LAB_READY 4
#define NFC_APDU_LAB_TX_MAX 256
#define NFC_APDU_LAB_HISTORY_MAX 12
#define NFC_APDU_RISK_PAYMENT 3
#define NFC_APDU_RISK_READ_ONLY 0
#define pdTRUE 1
#define pdFALSE 0
typedef int BaseType_t;
typedef int nfc_apdu_risk_t;
typedef int nfc_apdu_cmd_info_t;
typedef struct {int state,error;uint8_t history_count;uint32_t latest_sequence;} nfc_apdu_lab_status_t;
typedef struct {uint32_t sequence;} nfc_apdu_lab_entry_t;
static int risk,sends;static bool parsed_ok=true,send_ok=true;
static bool nfc_apdu_parse_command(const uint8_t *data,size_t length,int *parsed){(void)data;(void)length;*parsed=0;return parsed_ok;}
static int nfc_apdu_classify(const int *parsed){(void)parsed;return risk;}
#define NFC_APDU_LAB_STARTING 1
#define NFC_APDU_LAB_ERROR 6
#define APDU_LAB_QUEUE_DEPTH 3
#define APDU_LAB_TASK_STACK 12288
#define APDU_LAB_STOP_WAIT_MS 10
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define pdMS_TO_TICKS(n) (n)
#define ESP_LOGE(...) ((void)0)
#define portENTER_CRITICAL(p) do { assert(!locked);locked=true;}while(0)
#define portEXIT_CRITICAL(p) do { assert(locked);locked=false;}while(0)
static bool locked,s_is_running,s_cancel,queue_ok=true,create_ok=true,finish_early;
static const uint8_t NATIVE_OWNER;
static const void *s_owner;
static nfc_apdu_lab_status_t s_status;
static nfc_apdu_lab_entry_t s_history[12];
static uint8_t s_history_next;
static uint32_t s_sequence;
static void *s_queue;
typedef struct {uint8_t command[256];size_t command_len;int risk;} apdu_lab_request_t;
static int xQueueSend(void *queue,const void *request,int wait){assert(queue&&request&&wait==0&&locked);sends++;return send_ok;}
static int delays;
static void apdu_lab_task(void *arg){(void)arg;}
static void *xQueueCreate(int depth,int bytes){assert(!locked&&depth==3&&bytes>0);return queue_ok?(void*)1:NULL;}
static void xQueueReset(void *queue){assert(queue&&!locked);}
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core){
 (void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)core;
 assert(!locked&&s_is_running&&s_owner&&handle==NULL);
 if(finish_early)s_is_running=false;
 return create_ok;
}
static void vTaskDelay(int ticks){assert(ticks==10);delays++;s_is_running=false;}
/* PRODUCTION */
int main(void){
 static const uint8_t remote,other;
 assert(nfc_apdu_lab_start_owned(NULL)==HB_NFC_ERR_PARAM);
 queue_ok=false;assert(nfc_apdu_lab_start_owned(&remote)==ESP_ERR_NO_MEM);
 assert(!s_is_running&&s_owner==NULL);
 queue_ok=true;create_ok=false;assert(nfc_apdu_lab_start_owned(&remote)==ESP_ERR_NO_MEM);
 assert(!s_is_running&&s_owner==NULL);
 create_ok=true;assert(nfc_apdu_lab_start_owned(&remote)==HB_NFC_OK);
 assert(nfc_apdu_lab_start_owned(&other)==ESP_ERR_INVALID_STATE);
 assert(nfc_apdu_lab_request_stop_owned(&other)==ESP_ERR_INVALID_STATE&&!s_cancel);
 nfc_apdu_lab_stop();assert(!s_cancel&&!delays);
 assert(nfc_apdu_lab_request_stop_owned(&remote)==ESP_OK&&s_cancel);
 assert(nfc_apdu_lab_is_active_owned(&remote)&&!nfc_apdu_lab_is_active_owned(&other));
 assert(nfc_apdu_lab_start_owned(&other)==ESP_ERR_INVALID_STATE);
 s_is_running=false;assert(!nfc_apdu_lab_is_active_owned(&remote));
 assert(nfc_apdu_lab_start_owned(&NATIVE_OWNER)==HB_NFC_OK&&!s_cancel);
 nfc_apdu_lab_stop();assert(delays==1&&!s_is_running);
 assert(nfc_apdu_lab_start_owned(&remote)==HB_NFC_OK);s_status.state=NFC_APDU_LAB_READY;
 uint8_t command[]={0,0xA4,4,0};
 assert(nfc_apdu_lab_submit_owned(&other,command,4,true)==ESP_ERR_INVALID_STATE&&!sends);
 risk=1;assert(nfc_apdu_lab_submit_owned(&remote,command,4,false)==ESP_ERR_INVALID_STATE&&!sends);
 assert(nfc_apdu_lab_submit_owned(&remote,command,4,true)==HB_NFC_OK&&sends==1);
 risk=NFC_APDU_RISK_PAYMENT;assert(nfc_apdu_lab_submit_owned(&remote,command,4,true)==ESP_ERR_NOT_SUPPORTED&&sends==1);
 risk=0;send_ok=false;assert(nfc_apdu_lab_submit_owned(&remote,command,4,false)==ESP_ERR_TIMEOUT);send_ok=true;
 nfc_apdu_lab_status_t status={.state=99};
 assert(nfc_apdu_lab_status_owned(&other,&status)==ESP_ERR_INVALID_STATE&&status.state==99);
 assert(nfc_apdu_lab_status_owned(&remote,&status)==ESP_OK&&status.state==NFC_APDU_LAB_READY);
 s_history[0].sequence=42;s_history_next=1;s_status.history_count=1;
 nfc_apdu_lab_entry_t entry={.sequence=99};
 assert(!nfc_apdu_lab_history_owned(&other,0,&entry)&&entry.sequence==99);
 assert(nfc_apdu_lab_history_owned(&remote,0,&entry)&&entry.sequence==42);
 assert(!nfc_apdu_lab_history_owned(&remote,1,&entry));
 assert(nfc_apdu_lab_clear_history_owned(&other)==ESP_ERR_INVALID_STATE&&s_status.history_count==1);
 assert(nfc_apdu_lab_clear_history_owned(&remote)==ESP_OK&&s_status.history_count==0);
 assert(nfc_apdu_lab_request_stop_owned(&remote)==ESP_OK);
 int before=sends;assert(nfc_apdu_lab_submit_owned(&remote,command,4,true)==ESP_ERR_INVALID_STATE&&sends==before);
 s_is_running=false;
 finish_early=true;assert(nfc_apdu_lab_start_owned(&remote)==HB_NFC_OK);
 assert(!nfc_apdu_lab_is_active_owned(&remote));
 return 0;
}
"""
    with tempfile.TemporaryDirectory(prefix="nfc-apdu-owner-") as directory:
        path = Path(directory)
        (path / "test.c").write_text(source[:source.index("#include")] + fixture.replace("/* PRODUCTION */", production))
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", str(path / "test.c"), "-o", str(path / "test")], check=True)
        subprocess.run([str(path / "test")], check=True, timeout=10)
    print("APDU owner admission and cancellation tests passed")


if __name__ == "__main__":
    main()
