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


"""Validate P2P session admission, tickets, snapshots and asynchronous cleanup."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_nfc_p2p.c').read_text()
source='\n'.join(line for line in source.splitlines() if not line.startswith('#include'))
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
#define ESP_LOGD(tag,...) ((void)(tag))
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_ID_NFC_P2P_START 0
#define SPI_ID_NFC_P2P_STATUS 1
#define SPI_ID_NFC_P2P_STOP 2
#define NFC_P2P_PAYLOAD_COUNT 2
#define HB_NFC_OK 0
typedef int nfc_p2p_payload_t;
typedef struct {int state,error,payload;uint16_t negotiated_miu,attempts,ndef_len;uint8_t snep_response;bool running;} nfc_p2p_status_t;
typedef struct {uint16_t command,length,capacity,out_length;const uint8_t *payload;uint8_t *out;} host_rf_request_t;
static nfc_p2p_status_t snapshot;
static bool idle=true,fail_start;
static int cancels,starts;
static bool host_link_operations_are_idle(void){return idle;}
static int nfc_p2p_service_start(int payload){starts++;snapshot.payload=payload;if(fail_start)return 1;snapshot.running=true;return 0;}
static void nfc_p2p_service_cancel(void){cancels++;}
static void nfc_p2p_service_get_status(nfc_p2p_status_t *out){*out=snapshot;}
"""
main=r"""
int main(void){
 uint8_t out[20],payload[4]={1};host_rf_request_t r={.command=0,.length=1,.capacity=20,.payload=payload,.out=out};
 idle=false;assert(host_nfc_p2p_handle(&r)==2&&!starts);idle=true;
 payload[0]=2;assert(host_nfc_p2p_handle(&r)==1&&!starts);payload[0]=1;
 r.capacity=3;assert(host_nfc_p2p_handle(&r)==1);r.capacity=20;
 fail_start=true;assert(host_nfc_p2p_handle(&r)==2&&!host_nfc_p2p_is_active());fail_start=false;
 assert(host_nfc_p2p_handle(&r)==0&&r.out_length==4&&host_nfc_p2p_is_active());memcpy(payload,out,4);
 r.command=1;r.length=4;snapshot.state=4;snapshot.error=7;snapshot.negotiated_miu=128;snapshot.attempts=13;snapshot.ndef_len=24;snapshot.snep_response=0x81;
 assert(host_nfc_p2p_handle(&r)==0&&r.out_length==20&&out[4]==1&&out[5]==1&&out[6]==4&&out[7]==1&&out[8]==7&&out[12]==128&&out[14]==13&&out[16]==24&&out[18]==0x81&&!out[19]);
 payload[0]^=1;assert(host_nfc_p2p_handle(&r)==1);payload[0]^=1;
 r.command=2;r.capacity=0;assert(host_nfc_p2p_handle(&r)==1&&!cancels);r.capacity=20;
 assert(host_nfc_p2p_handle(&r)==0&&out[0]==1&&host_nfc_p2p_is_active());
 host_nfc_p2p_disconnect();assert(host_nfc_p2p_is_active());r.command=1;assert(host_nfc_p2p_handle(&r)==1);
 snapshot.running=false;host_nfc_p2p_disconnect();assert(!host_nfc_p2p_is_active());
 r.command=0;r.length=1;payload[0]=0;assert(host_nfc_p2p_handle(&r)==0);memcpy(payload,out,4);
 snapshot.running=false;r.command=2;r.length=4;assert(host_nfc_p2p_handle(&r)==0&&!out[0]&&!host_nfc_p2p_is_active());
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+source+main)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('P2P wire bounds, tickets, snapshot and deferred disconnect cleanup passed')
