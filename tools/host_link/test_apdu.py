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


"""Exercise production APDU transport bounds, ownership and lease handling."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    source = (ROOT / "firmware_p4/components/Service/host_link/host_link_apdu.c").read_text()
    production = re.sub(r'^#include .+\n', '', source, flags=re.M)
    header = (ROOT / "firmware_p4/components/Applications/nfc/include/nfc_apdu_lab.h").read_text()
    header = header[header.index('#define NFC_APDU_LAB_TX_MAX'):header.index('/** Start')]
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef int hb_nfc_err_t;
typedef int hb_nfc_protocol_t;
typedef int nfc_apdu_risk_t;
typedef struct {uint16_t command;const uint8_t *payload;size_t length;uint8_t *out;size_t capacity,out_length;} host_rf_request_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_TIMEOUT 3
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_NFC_APDU_START 0x1230
#define SPI_ID_NFC_APDU_STATUS 0x1231
#define SPI_ID_NFC_APDU_STOP 0x1232
#define SPI_ID_NFC_APDU_SUBMIT 0x1233
#define SPI_ID_NFC_APDU_HISTORY 0x1234
#define SPI_ID_NFC_APDU_CLEAR 0x1235
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
/* HEADER */
static bool active,rf_busy,protocol_busy,mutation_busy,allocate=true;
static int start_error,stops,submits,clears;
static int64_t now;
static nfc_apdu_lab_status_t snapshot;
static int64_t esp_timer_get_time(void){return now;}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static const char *esp_err_to_name(int error){(void)error;return "error";}
static void *heap_caps_malloc(size_t size,int caps){assert(caps==3);return allocate?malloc(size):NULL;}
static bool host_rf_is_active(void){return rf_busy;}
static bool host_nfc_protocol_is_active(void){return protocol_busy;}
static bool host_nfc_mutation_is_active(void){return mutation_busy;}
static bool nfc_apdu_lab_is_active_owned(const void *owner){assert(owner);return active;}
static int nfc_apdu_lab_request_stop_owned(const void *owner){assert(owner);stops++;return 0;}
static int nfc_apdu_lab_start_owned(const void *owner){assert(owner);if(active)return 2;if(start_error)return start_error;active=true;memset(&snapshot,0,sizeof(snapshot));snapshot.state=NFC_APDU_LAB_STARTING;return 0;}
static int nfc_apdu_lab_status_owned(const void *owner,nfc_apdu_lab_status_t *out){assert(owner);*out=snapshot;return 0;}
static int nfc_apdu_lab_submit_owned(const void *owner,const uint8_t *data,size_t length,bool confirmed){assert(owner&&length==4&&data[1]==0xA4&&confirmed);submits++;return 0;}
static int nfc_apdu_lab_clear_history_owned(const void *owner){assert(owner);clears++;return 0;}
static bool nfc_apdu_lab_history_owned(const void *owner,uint8_t index,nfc_apdu_lab_entry_t *entry){assert(owner);if(index)return false;memset(entry,0,sizeof(*entry));entry->sequence=42;entry->tx_len=256;entry->rx_len=768;entry->sw=0x9000;memset(entry->tx,0xA4,256);memset(entry->rx,0x55,768);return true;}
/* PRODUCTION */
int main(void){
 uint8_t out[1200],payload[300]={0};host_rf_request_t request={SPI_ID_NFC_APDU_START,NULL,0,out,sizeof(out),0};
 rf_busy=true;assert(host_apdu_handle(&request)==SPI_STATUS_BUSY);rf_busy=false;
 start_error=2;assert(host_apdu_handle(&request)==SPI_STATUS_BUSY);start_error=0;
 assert(host_apdu_handle(&request)==SPI_STATUS_OK&&request.out_length==4);memcpy(payload,out,4);
 assert(host_apdu_is_active());request.command=SPI_ID_NFC_APDU_STATUS;request.payload=payload;request.length=4;
 payload[0]++;assert(host_apdu_handle(&request)==SPI_STATUS_INVALID_ARG);payload[0]--;
 assert(host_apdu_handle(&request)==SPI_STATUS_OK&&request.out_length==68&&out[4]==1);
 request.command=SPI_ID_NFC_APDU_SUBMIT;payload[4]=1;payload[5]=0;payload[6]=0xA4;request.length=9;
 assert(host_apdu_handle(&request)==SPI_STATUS_OK&&submits==1);payload[4]=2;assert(host_apdu_handle(&request)==SPI_STATUS_INVALID_ARG);payload[4]=0;
 request.command=SPI_ID_NFC_APDU_HISTORY;request.length=5;
 assert(host_apdu_handle(&request)==SPI_STATUS_OK&&request.out_length==1050&&out[26]==0xA4&&out[282]==0x55);
 request.capacity=100;assert(host_apdu_handle(&request)==SPI_STATUS_INVALID_ARG);request.capacity=sizeof(out);
 allocate=false;assert(host_apdu_handle(&request)==SPI_STATUS_ERROR);allocate=true;
 request.command=SPI_ID_NFC_APDU_CLEAR;request.length=4;assert(host_apdu_handle(&request)==SPI_STATUS_OK&&clears==1);
 now=10000000;host_apdu_tick();assert(stops==1&&host_apdu_is_active());
 host_apdu_disconnect();assert(stops==2&&host_apdu_is_active());
 request.command=SPI_ID_NFC_APDU_STATUS;assert(host_apdu_handle(&request)==SPI_STATUS_INVALID_ARG);
 request.command=SPI_ID_NFC_APDU_STOP;request.payload=NULL;request.length=0;
 assert(host_apdu_handle(&request)==SPI_STATUS_OK&&out[0]==0&&out[4]==1);
 active=false;assert(host_apdu_handle(&request)==SPI_STATUS_OK&&out[4]==0);
 return 0;
}
"""
    fixture = fixture.replace("/* HEADER */", header).replace("/* PRODUCTION */", production)
    with tempfile.TemporaryDirectory(prefix="host-apdu-") as directory:
        path = Path(directory)
        (path / "test.c").write_text(source[:source.index('#include')] + fixture)
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        str(path / "test.c"), "-o", str(path / "test")], check=True)
        subprocess.run([str(path / "test")], check=True, timeout=10)
    print("APDU transport bounds, session and lease tests passed")


if __name__ == "__main__":
    main()
