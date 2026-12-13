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

"""Exercise native boolean detector starts and session rollback dispatch."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/spi_bridge/bt_dispatcher.c").read_text()
start = source.index("static spi_status_t bt_open_session(")
helper = source[start:source.index("\n}\n", start)+3]
start = source.index("    case SPI_ID_BT_APP_SKIMMER:")
cases = source[start:source.index("    case SPI_ID_MESH_BLE_INIT:", start)]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint16_t spi_id_t;
typedef int spi_status_t;
typedef void (*session_kill_cb_t)(spi_id_t);
typedef struct {uint32_t session_id;} spi_session_resp_t;
#define SPI_ID_BT_APP_SKIMMER 0x264
#define SPI_ID_BT_APP_TRACKER 0x265
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_SESSION_INVALID_ID 0
static bool ready,started;
static uint32_t next_session;
static unsigned starts,opens,stops;
static session_kill_cb_t retained;
static bool bt_ensure_service_ready(void){return ready;}
static bool skimmer_detector_start(void){starts++;return started;}
static bool tracker_detector_start(void){starts++;return started;}
static void skimmer_detector_stop(void){stops++;}
static void tracker_detector_stop(void){stops++;}
static void killed_skimmer(spi_id_t op){(void)op;skimmer_detector_stop();}
static void killed_tracker(spi_id_t op){(void)op;tracker_detector_stop();}
static uint32_t session_manager_start(spi_id_t op,session_kill_cb_t cb){(void)op;opens++;retained=cb;return next_session;}
/* HELPER */
static int dispatch(uint16_t op,uint8_t *out_resp_payload,uint8_t *out_resp_len){
 switch(op){
/* CASES */
 default:return 1;
 }
}
int main(void){
 const uint16_t operations[]={SPI_ID_BT_APP_SKIMMER,SPI_ID_BT_APP_TRACKER};
 for(unsigned i=0;i<2;i++){
  uint8_t bytes[4]={0},length=0;starts=opens=stops=0;
  ready=false;started=true;next_session=9;
  assert(dispatch(operations[i],bytes,&length)==SPI_STATUS_ERROR);assert(starts==0&&opens==0);
  ready=true;started=false;
  assert(dispatch(operations[i],bytes,&length)==SPI_STATUS_ERROR);assert(starts==1&&opens==0);
  started=true;next_session=0;
  assert(dispatch(operations[i],bytes,&length)==SPI_STATUS_ERROR);assert(stops==1&&opens==1);
  next_session=9;
  assert(dispatch(operations[i],bytes,&length)==SPI_STATUS_OK);assert(length==4&&bytes[0]==9&&opens==2&&stops==1);
  retained(operations[i]);assert(stops==2);
 }
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-detectors-") as temporary:
 path=Path(temporary)
 (path/"test.c").write_text(fixture.replace("/* HELPER */",helper).replace("/* CASES */",cases))
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
 subprocess.run([str(path/"test")],check=True,timeout=10)
print("Detector start, failure, session rollback and stop dispatch passed")
