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


"""Exercise P2P task completion before task creation returns."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / 'firmware_p4/components/Service/nfc_p2p/nfc_p2p_service.c').read_text()
finish = source[source.index('static void finish('):source.index('static hb_nfc_err_t\nbuild_payload')]
api = source[source.index('hb_nfc_err_t nfc_p2p_service_start('):source.index('void nfc_p2p_service_get_status(')]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int hb_nfc_err_t;
typedef int nfc_p2p_state_t;
typedef int nfc_p2p_payload_t;
typedef int BaseType_t;
#define HB_NFC_OK 0
#define HB_NFC_ERR_PARAM 1
#define HB_NFC_ERR_INTERNAL 2
#define ESP_ERR_INVALID_STATE 3
#define NFC_P2P_PAYLOAD_COUNT 2
#define NFC_P2P_STATE_INITIALIZING 1
#define NFC_P2P_STATE_ERROR 2
#define P2P_TASK_STACK 6144
#define P2P_STOP_POLL_MS 10
#define SYS_PRIO_SERVICE_HI 1
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
static struct { int state,error,payload; bool running; } s_status;
static bool s_cancel;
static int mode, delays;
static void finish(nfc_p2p_state_t state,hb_nfc_err_t error);
static void p2p_task(void *arg) { (void)arg; finish(0,0); }
static int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name,
 unsigned stack,void *arg,int priority,void *handle,int core) {
 (void)name;(void)stack;(void)priority;(void)core;assert(handle==NULL);
 if(mode==1)return 0;
 if(mode==0)fn(arg);
 return pdPASS;
}
static void vTaskDelay(int ticks) {
 assert(ticks==P2P_STOP_POLL_MS);assert(s_cancel);assert(++delays==1);
 finish(0,0);
}
"""
main = r"""
int main(void) {
 assert(nfc_p2p_service_start(-1)==HB_NFC_ERR_PARAM);
 assert(nfc_p2p_service_start(2)==HB_NFC_ERR_PARAM);
 for(int i=0;i<3;i++) {
  assert(nfc_p2p_service_start(0)==HB_NFC_OK);
  assert(!s_status.running);
  nfc_p2p_service_stop();assert(!delays);
 }
 mode=1;assert(nfc_p2p_service_start(0)==HB_NFC_ERR_INTERNAL);
 assert(!s_status.running);
 mode=2;assert(nfc_p2p_service_start(1)==HB_NFC_OK);
 assert(s_status.running);
 assert(nfc_p2p_service_start(0)==ESP_ERR_INVALID_STATE);
 nfc_p2p_service_stop();assert(!s_status.running&&delays==1);
 mode=0;assert(nfc_p2p_service_start(0)==HB_NFC_OK);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / 'test.c').write_text(fixture + finish + api + main)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', str(path / 'test.c'),
                    '-o', str(path / 'test')], check=True)
    subprocess.run([str(path / 'test')], check=True)
print('P2P early completion, creation failure, busy admission and stop/reentry passed')
