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

"""Exercise synchronized detector snapshots with production copy functions."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_TIMEOUT 2
#define ESP_ERR_INVALID_SIZE 3
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define TRACKER_MUTEX_TIMEOUT_MS 100
#define SKIMMER_MUTEX_CLEAR_MS 200
typedef struct {uint8_t type;uint8_t val[6];} ble_addr_t;
typedef int tracker_detector_type_t;
#define TRACKER_DETECTOR_PAYLOAD_SAMPLE_SIZE 10
/* TYPE */
static void *s_list_mutex;
static bool locked,fail_lock;
static atomic_bool s_is_running;
static unsigned takes,gives;
static uint16_t s_KIND_count;
static KIND_detector_record_t records[2];
static KIND_detector_record_t *s_found_PLURAL=records;
static int xSemaphoreTake(void *lock,int timeout){assert(lock&&timeout>0&&!locked);takes++;if(fail_lock)return 0;locked=true;return 1;}
static void xSemaphoreGive(void *lock){assert(lock&&locked);locked=false;gives++;}
/* FUNCTION */
int main(void){
 KIND_detector_record_t output[3];memset(output,0x5a,sizeof(output));
 uint16_t count=99;bool active=true;
 assert(KIND_detector_snapshot(output,2,&count,&active)==ESP_OK);assert(count==0&&!active&&takes==0);
 assert(KIND_detector_snapshot(NULL,1,&count,&active)==ESP_ERR_INVALID_ARG);
 assert(KIND_detector_snapshot(output,2,NULL,&active)==ESP_ERR_INVALID_ARG);
 assert(KIND_detector_snapshot(output,2,&count,NULL)==ESP_ERR_INVALID_ARG);
 s_list_mutex=(void *)1;fail_lock=true;count=99;active=true;
 assert(KIND_detector_snapshot(output,2,&count,&active)==ESP_ERR_TIMEOUT);assert(count==0&&!active&&!locked&&gives==0);
 fail_lock=false;s_is_running=true;s_KIND_count=2;memset(records,0x31,sizeof(records));
 assert(KIND_detector_snapshot(output,1,&count,&active)==ESP_ERR_INVALID_SIZE);assert(count==2&&active&&!locked&&gives==1);
 for(unsigned i=0;i<sizeof(output);i++)assert(((uint8_t *)output)[i]==0x5a);
 assert(KIND_detector_snapshot(output,2,&count,&active)==ESP_OK);assert(count==2&&active&&!locked&&gives==2);
 assert(memcmp(output,records,sizeof(records))==0);memset(records,0,sizeof(records));assert(((uint8_t *)output)[0]==0x31);
 for(unsigned i=sizeof(records);i<sizeof(output);i++)assert(((uint8_t *)output)[i]==0x5a);
 s_KIND_count=0;s_is_running=false;
 assert(KIND_detector_snapshot(NULL,0,&count,&active)==ESP_OK);assert(count==0&&!active&&!locked&&gives==3);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-detector-snapshot-") as temporary:
 for kind,plural in [("tracker","trackers"),("skimmer","skimmers")]:
  source=(ROOT/f"firmware_c5/components/Applications/bluetooth/{kind}_detector.c").read_text()
  header=(ROOT/f"firmware_c5/components/Applications/bluetooth/include/{kind}_detector.h").read_text()
  start=source.index(f"esp_err_t {kind}_detector_snapshot(")
  function=source[start:source.index("\n}\n",start)+3]
  start=header.index("typedef struct {")
  end=f"}} {kind}_detector_record_t;"
  record=header[start:header.index(end,start)+len(end)]
  path=Path(temporary)/kind;path.mkdir()
  (path/"test.c").write_text(fixture.replace("KIND",kind).replace("PLURAL",plural).replace("/* TYPE */",record).replace("/* FUNCTION */",function))
  subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
  subprocess.run([str(path/"test")],check=True,timeout=10)
print("Detector snapshot locking, copy isolation, capacity and failure tests passed")
