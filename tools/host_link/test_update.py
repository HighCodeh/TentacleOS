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

"""Check the actual remote OTA adapter against the updater contract."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_update.c').read_text()
source=re.sub(r'^#include.*$', '', source, flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 0x103
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_ID_HOST_UPDATE_START 0x5a
#define SPI_ID_HOST_UPDATE_STATUS 0x5b
#define SPI_ID_HOST_UPDATE_CANCEL 0x5c
#define OTA_ONLINE_URL_SIZE 224
#define OTA_ONLINE_INSTALL 2
typedef int ota_online_action_t;
typedef struct {int state; bool is_busy,is_local_http,is_migration;uint8_t percent;uint32_t received,total;char version[32],message[112];} ota_online_snapshot_t;
static unsigned starts,cancels;
static int expected_action;
static bool expected_ethernet;
static esp_err_t start_error;
static void ota_online_get(ota_online_snapshot_t *out) {
 *out=(ota_online_snapshot_t){.state=4,.is_local_http=true,.percent=100,.received=0x123456,.total=0x123456};
 strcpy(out->version,"1.6.0");strcpy(out->message,"Verified");
}
static esp_err_t ota_online_start(int action,const char *server,bool ethernet) {
 assert(action==expected_action);assert(strcmp(server,"192.168.1.2:8000")==0);assert(ethernet==expected_ethernet);starts++;return start_error;
}
static void ota_online_cancel(void) {cancels++;}
#define ESP_LOGW(...) ((void)TAG)
"""
test=r"""
int main(void) {
 uint8_t out[256],request[]={0,0,'1','9','2','.','1','6','8','.','1','.','2',':','8','0','0','0'};uint16_t length=99;
 assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_OK && starts==1);
 for(int action=0;action<=OTA_ONLINE_INSTALL;action++) {
   for(int route=0;route<2;route++) {
     expected_action=action;expected_ethernet=route;request[0]=action;request[1]=route;
     unsigned before=starts;
     assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_OK);
     assert(starts==before+1 && length==0);
   }
 }
 request[0]=0;request[1]=2;
 unsigned before=starts;
 assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(starts==before);
 expected_action=0;expected_ethernet=false;request[1]=0;
 start_error=ESP_ERR_INVALID_STATE;
 assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_BUSY);
 request[0]=3;
 assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 request[0]=0;request[5]=0;
 assert(host_update_handle(0x5a,request,sizeof(request),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_update_handle(0x5a,NULL,1,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_update_handle(0x5b,NULL,0,out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(length==26 && out[0]==4 && out[1]==2 && out[2]==100);
 assert(out[3]==0x56 && out[4]==0x34 && out[5]==0x12 && out[6]==0);
 assert(out[11]==5 && out[12]==8 && memcmp(out+13,"1.6.0Verified",13)==0);
 assert(host_update_handle(0x5b,NULL,0,out,12,&length)==SPI_STATUS_ERROR);
 assert(host_update_handle(0x5c,NULL,0,out,sizeof(out),&length)==SPI_STATUS_OK && cancels==1);
 puts("Remote OTA adapter bounds, state encoding and service errors passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+source+test)
 subprocess.run(['cc','-std=c11','-D_DARWIN_C_SOURCE','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
