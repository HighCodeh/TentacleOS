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

"""Validate detector wire snapshots, session identity, bounds and cleanup."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_c5/components/Service/spi_bridge/bt_dispatcher.c").read_text()
start=source.index("static spi_status_t read_detector_record(")
body=source[start:source.index("\n}\n",start)+3]
defs="\n".join(line for line in source.splitlines() if line.startswith("#define BT_DETECTOR_"))
records=[]
for kind in ["tracker","skimmer"]:
 header=(ROOT/f"firmware_c5/components/Applications/bluetooth/include/{kind}_detector.h").read_text()
 start=header.index("typedef struct {");end=f"}} {kind}_detector_record_t;"
 records.append(header[start:header.index(end,start)+len(end)])
manager=(ROOT/"firmware_c5/components/Service/spi_bridge/session_manager.c").read_text()
start=manager.index("bool session_manager_matches(")
match=manager[start:manager.index("\n}\n",start)+3]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef int spi_status_t;
typedef int esp_err_t;
typedef uint16_t spi_id_t;
typedef struct {uint8_t type;uint8_t val[6];} ble_addr_t;
typedef int tracker_detector_type_t;
#define TRACKER_DETECTOR_PAYLOAD_SAMPLE_SIZE 10
#define TRACKER_DETECTOR_MAX_RESULTS 50
#define SKIMMER_DETECTOR_MAX_RESULTS 50
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_SESSION_INVALID_ID 0
#define ESP_OK 0
#define SPI_ID_BT_APP_TRACKER 0x265
#define SPI_ID_BT_APP_SKIMMER 0x264
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
#define portMAX_DELAY 0
static void *s_mutex=(void *)1;
static struct {uint32_t id;spi_id_t op_id;} s_session;
static bool locked,fail_alloc,fail_copy,replace_session;
static unsigned allocations,releases;
static void xSemaphoreTake(void *lock,int wait){(void)wait;assert(lock&&!locked);locked=true;}
static void xSemaphoreGive(void *lock){assert(lock&&locked);locked=false;}
/* MATCH */
/* RECORDS */
static void *heap_caps_calloc(size_t count,size_t size,int caps){assert(count==50&&caps==3);if(fail_alloc)return NULL;allocations++;return calloc(count,size);}
static void checked_free(void *data){if(data)releases++;free(data);}
static int64_t esp_timer_get_time(void){return 9000000;}
static int tracker_detector_snapshot(void *records,uint16_t capacity,uint16_t *count,bool *active){
 assert(capacity==50);if(fail_copy)return 1;*count=1;*active=true;
 tracker_detector_record_t *r=records;r->addr.val[0]=0x12;r->addr.type=1;r->rssi=-55;r->last_seen=8000;r->type=2;memset(r->type_str,'A',sizeof(r->type_str));memset(r->payload_sample,0xab,10);
 if(replace_session)s_session.id=10;
 return 0;
}
static int skimmer_detector_snapshot(void *records,uint16_t capacity,uint16_t *count,bool *active){
 assert(capacity==50);if(fail_copy)return 1;*count=1;*active=false;
 skimmer_detector_record_t *r=records;r->addr.val[0]=0x34;r->rssi=-90;r->last_seen=5000;memset(r->name,'B',32);memset(r->detection_reason,'C',32);return 0;
}
/* DEFINES */
#define free checked_free
/* BODY */
#undef free
int main(void){
 uint8_t request[6]={0,9,0,0,0,0},out[100];uint8_t len=0;
 assert(!session_manager_matches(0,SPI_ID_BT_APP_TRACKER));
 assert(read_detector_record(NULL,6,out,&len)==SPI_STATUS_INVALID_ARG);
 assert(read_detector_record(request,5,out,&len)==SPI_STATUS_INVALID_ARG);
 request[0]=2;assert(read_detector_record(request,6,out,&len)==SPI_STATUS_INVALID_ARG);request[0]=0;
 s_session.id=9;s_session.op_id=SPI_ID_BT_APP_SKIMMER;
 assert(read_detector_record(request,6,out,&len)==SPI_STATUS_INVALID_ARG);assert(allocations==0);
 s_session.op_id=SPI_ID_BT_APP_TRACKER;fail_alloc=true;
 assert(read_detector_record(request,6,out,&len)==SPI_STATUS_ERROR);fail_alloc=false;
 fail_copy=true;assert(read_detector_record(request,6,out,&len)==SPI_STATUS_ERROR);assert(allocations==releases);fail_copy=false;
 replace_session=true;assert(read_detector_record(request,6,out,&len)==SPI_STATUS_ERROR);assert(allocations==releases);replace_session=false;s_session.id=9;
 memset(out,0x5a,sizeof(out));assert(read_detector_record(request,6,out,&len)==0);assert(len==97&&out[0]==1&&out[2]==1&&out[3]==1&&out[5]==1&&out[6]==9);
 assert(out[10]==0x12&&out[16]==1&&(int8_t)out[17]==-55&&out[18]==0xe8&&out[19]==3&&out[22]==2&&out[23]=='A'&&out[54]==0&&out[87]==0xab&&out[97]==0x5a);
 request[5]=1;assert(read_detector_record(request,6,out,&len)==0);assert(len==10&&out[3]==1&&out[4]==1&&out[5]==0);
 request[0]=1;request[5]=0;s_session.op_id=SPI_ID_BT_APP_SKIMMER;
 assert(read_detector_record(request,6,out,&len)==0);assert(len==97&&out[2]==0&&out[10]==0x34&&(int8_t)out[17]==-90&&out[23]=='B'&&out[54]==0&&out[55]=='C'&&out[86]==0);
 assert(allocations==releases&&!locked);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-detector-wire-") as directory:
 path=Path(directory)
 (path/"test.c").write_text(fixture.replace("/* MATCH */",match).replace("/* RECORDS */","\n".join(records)).replace("/* DEFINES */",defs).replace("/* BODY */",body))
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
 subprocess.run([str(path/"test")],check=True,timeout=10)
print("Detector wire encoding, identity, allocation failure and cleanup tests passed")
