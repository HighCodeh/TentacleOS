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

"""Exercise production RF-audio ownership; hardware worker is not simulated."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/rf_audio/rf_audio.c").read_text()
state = source[source.index("static portMUX_TYPE s_lock"):source.index("static void worker(")]
start = source[source.index("esp_err_t rf_audio_session_start("):]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NO_MEM 0x101
#define RF_AUDIO_STACK_BYTES 6144
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define ESP_LOGE(...) ((void)0)
enum {RF_AUDIO_IDLE,RF_AUDIO_LISTENING,RF_AUDIO_ERROR};
typedef struct {bool active,live;int phase;esp_err_t error;} rf_audio_status_t;
static int fail_task,created;
static void worker(void *p){(void)p;}
static void led_signal_error(void){}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,unsigned stack,void *arg,unsigned priority,void *handle,int core){
 (void)name;(void)arg;(void)handle;assert(fn==worker);assert(stack==RF_AUDIO_STACK_BYTES);assert(priority==SYS_PRIO_SERVICE_HI);assert(core==SYS_CORE_RADIO);created++;return !fail_task;
}
"""
checks = r"""
int main(void){
 char a,b;rf_audio_status_t done={0};
 assert(rf_audio_session_start(NULL,true)==ESP_ERR_INVALID_ARG);
 assert(rf_audio_session_stop(NULL)==ESP_ERR_INVALID_ARG);
 assert(!rf_audio_session_is_active(NULL));assert(created==0);
 assert(rf_audio_session_start(&a,true)==ESP_OK);assert(s_status.live);
 assert(rf_audio_session_start(&b,false)==ESP_ERR_INVALID_STATE);assert(created==1);
 assert(rf_audio_session_stop(&b)==ESP_ERR_NOT_FOUND);assert(!atomic_load(&s_stop));
 rf_audio_stop();assert(!atomic_load(&s_stop));assert(rf_audio_session_is_active(&a));
 assert(rf_audio_session_stop(&a)==ESP_OK);assert(atomic_load(&s_stop));
 assert(rf_audio_session_is_active(&a));assert(rf_audio_session_start(&b,false)==ESP_ERR_INVALID_STATE);
 publish(&done);assert(!rf_audio_session_is_active(&a));assert(s_owner==NULL);
 fail_task=1;assert(rf_audio_session_start(&b,false)==ESP_ERR_NO_MEM);assert(!rf_audio_session_is_active(&b));assert(s_owner==NULL);
 fail_task=0;assert(rf_audio_start()==ESP_OK);assert(!s_status.live);assert(!atomic_load(&s_stop));
 assert(rf_audio_session_stop(&a)==ESP_ERR_NOT_FOUND);rf_audio_stop();assert(atomic_load(&s_stop));
 publish(&done);assert(rf_audio_start_live()==ESP_OK);assert(s_status.live);publish(&done);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rf-audio-owner-") as directory:
    path=Path(directory);(path/"test.c").write_text(fixture+state+start+checks)
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True,timeout=10)
print("RF audio ownership: contention, foreign stop, deferred release, task failure and native wrappers passed.")
