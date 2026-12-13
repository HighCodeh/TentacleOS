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


"""Validate bounded EMV wire responses and owner-session routing."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/host_link/host_link_emv.c").read_text()
source=re.sub(r'^#include[^\n]*\n','',source,flags=re.M)
header=(ROOT/"firmware_p4/components/Applications/nfc/protocols/emv/include/emv.h").read_text()
types=header[header.index('#define EMV_AID_MAX_LEN'):header.index('/** Validate selected FCI')]
types+=header[header.index('#define EMV_FIELD_BYTES'):header.index('hb_nfc_err_t emv_decode_metadata')]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_NFC_EMV_START 0x38
#define SPI_ID_NFC_EMV_STATUS 0x39
#define SPI_ID_NFC_EMV_STOP 0x3a
#define SPI_ID_NFC_EMV_CARD 0x3b
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define NFC_EMV_SERVICE_MAX_APPS 8
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static bool allocation_ok=true,rf_busy,active;static int start_error,cancels;
static void led_signal_warning(void){}static void led_signal_error(void){}
static void *heap_caps_calloc(size_t count,size_t size,int caps){assert(caps==3);return allocation_ok?calloc(count,size):NULL;}
static bool host_rf_is_active(void){return rf_busy;}
static bool host_apdu_is_active(void){return false;}
static bool host_nfc_protocol_is_active(void){return false;}
static bool host_nfc_mutation_is_active(void){return false;}
typedef struct {uint16_t command;const uint8_t *payload;size_t length;uint8_t *out;size_t capacity,out_length;}host_rf_request_t;
"""
after_types=r"""
typedef struct {emv_profile_t profile;}nfc_emv_card_t;
typedef struct {int err,failed_stage;struct{uint8_t uid[10],uid_len;}card;int app_error[8];char saved[8][32];uint16_t ppse_sw;size_t app_count;}result_t;
typedef struct {bool running,cancelled;int stage;result_t result;}nfc_emv_service_status_t;
static nfc_emv_service_status_t native_status;static nfc_emv_card_t native_card;
static bool nfc_emv_service_is_active(const void *owner){assert(owner);return active;}
static int nfc_emv_service_cancel(const void *owner){assert(owner);cancels++;return 0;}
static int nfc_emv_service_start(const void *owner,const char *filename){assert(owner);if(filename)assert(!strcmp(filename,"saved.nfc"));if(!start_error)active=true;return start_error;}
static int nfc_emv_service_status(const void *owner,nfc_emv_service_status_t *out){assert(owner);*out=native_status;return 0;}
static int nfc_emv_service_card(const void *owner,size_t index,nfc_emv_card_t *out){assert(owner&&index==0);*out=native_card;return 0;}
"""
checks=r"""
int main(void){
 uint8_t out[2048],payload[5]={0};host_rf_request_t request={.command=SPI_ID_NFC_EMV_START,.out=out,.capacity=sizeof(out)};
 rf_busy=true;assert(host_emv_handle(&request)==SPI_STATUS_BUSY);rf_busy=false;
 start_error=ESP_ERR_NO_MEM;assert(host_emv_handle(&request)==SPI_STATUS_ERROR);start_error=0;
 assert(host_emv_handle(&request)==SPI_STATUS_OK&&request.out_length==4);memcpy(payload,out,4);assert(payload[0]);
 request.command=SPI_ID_NFC_EMV_STATUS;request.payload=payload;request.length=4;native_status.stage=2;
 assert(host_emv_handle(&request)==SPI_STATUS_OK&&request.out_length==32&&out[4]==1&&out[6]==2);
 payload[0]++;assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG);payload[0]--;
 request.command=SPI_ID_NFC_EMV_CARD;request.length=5;native_status.result.app_count=1;native_status.running=true;
 assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG);native_status.running=false;
 native_card.profile.app.aid_len=16;memset(native_card.profile.app.aid,0xaa,16);native_card.profile.log_count=16;native_card.profile.is_complete=true;
 for(size_t f=0;f<EMV_FIELD_COUNT;f++){native_card.profile.length[f]=27;memset(native_card.profile.value[f],0x55,27);}
 for(size_t r=0;r<16;r++)for(size_t f=0;f<6;f++){native_card.profile.logs[r].length[f]=6;memset(native_card.profile.logs[r].value[f],0x99,6);}
 assert(host_emv_handle(&request)==SPI_STATUS_OK);assert(request.out_length==84+14*28+16*6*7);assert(out[5]==1&&out[6]==16&&out[7]==16&&out[84]==27&&out[85]==0x55&&out[request.out_length-1]==0x99);
 request.capacity=request.out_length-1;assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG&&request.out_length==0);request.capacity=sizeof(out);
 native_card.profile.length[0]=28;assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG);native_card.profile.length[0]=27;
 payload[4]=1;assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG);payload[4]=0;
 allocation_ok=false;assert(host_emv_handle(&request)==SPI_STATUS_ERROR);allocation_ok=true;
 host_emv_disconnect();assert(cancels==1&&host_emv_is_active());request.command=SPI_ID_NFC_EMV_STATUS;request.length=4;assert(host_emv_handle(&request)==SPI_STATUS_INVALID_ARG);
 request.command=SPI_ID_NFC_EMV_STOP;request.length=0;assert(host_emv_handle(&request)==SPI_STATUS_OK&&out[0]==0&&out[4]==1&&out[14]==0&&cancels==2);
 active=false;assert(!host_emv_is_active());return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/"test.c").write_text(fixture+types+after_types+source+checks)
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-Wno-unused-variable","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
 subprocess.run([str(path/"test")],check=True)
print("EMV transport bounds, maximum field/log payloads and stale sessions passed")
