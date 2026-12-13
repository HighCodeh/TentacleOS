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

"""Exercise production player startup/cleanup with allocation and driver failures."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/media_player/media_player.c").read_text()
def function(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]
constants = "\n".join(line for line in source.splitlines() if line.startswith("#define PLAYER_"))
context = re.search(r"typedef struct \{\n  FILE \*file;.*?} media_player_context_t;", source, re.S).group()
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NO_MEM 3
#define ESP_ERR_NOT_FOUND 4
#define MEDIA_PLAYER_PATH_MAX 256
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_UI 1
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
typedef struct {bool active,paused;uint32_t position_ms,duration_ms,sample_rate;esp_err_t error;}media_player_status_t;
static media_player_status_t s_status;
static int s_lock;
static const void *s_owner;
static atomic_bool s_stop,s_pause,s_seek_pending;
static uint32_t s_seek_ms;
static bool s_is_wav;
static unsigned allocations,fail_allocation,live_allocations;
static unsigned holds,stops,delays,deletes;
static bool fail_task,fail_power,fail_open;
static int stop_failures,play_error;
static void (*pending_worker)(void*);
static void *pending_arg;
static void *allocate(size_t size,unsigned caps){assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));if(++allocations==fail_allocation)return NULL;void *p=malloc(size);assert(p);live_allocations++;return p;}
static void release(void *p){if(p){assert(live_allocations);live_allocations--;free(p);}}
#define heap_caps_malloc allocate
#define free release
static int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void*),const char *name,unsigned bytes,void *arg,unsigned priority,void *handle,unsigned core,unsigned caps){(void)name;(void)handle;assert(bytes==8192&&priority==4&&core==1&&caps==3);if(fail_task)return 0;pending_worker=fn;pending_arg=arg;return pdPASS;}
static void vTaskDeleteWithCaps(void *p){assert(p==NULL);deletes++;}
static void vTaskDelay(unsigned ticks){assert(ticks>0);delays++;}
static int power_manager_no_sleep_acquire(void){if(fail_power)return ESP_FAIL;holds++;return ESP_OK;}
static void power_manager_no_sleep_release(void){assert(holds);holds--;}
static int audio_i2s_stream_stop_checked(void){stops++;if(stop_failures){stop_failures--;return ESP_FAIL;}return ESP_OK;}
static void led_signal_info(void){}
static void led_signal_warning(void){}
static FILE *open_mock(const char *path,const char *mode){assert((strncmp(path,"/sdcard/",8)==0||strncmp(path,"/assets/",8)==0)&&strcmp(mode,"rb")==0);return fail_open?NULL:tmpfile();}
#define fopen open_mock
"""
playback = r"""
static esp_err_t play_wav(media_player_context_t *ctx){assert(ctx->file&&ctx->input&&ctx->pcm&&ctx->mono);ctx->has_audio=true;return play_error;}
static esp_err_t play_mp3(media_player_context_t *ctx){return play_wav(ctx);}
"""
tests = r"""
static void reset(void){assert(live_allocations==0&&holds==0&&!s_status.active);allocations=fail_allocation=stops=delays=deletes=0;fail_task=fail_power=fail_open=false;stop_failures=play_error=0;pending_worker=NULL;pending_arg=NULL;}
static void finish(void){assert(pending_worker);pending_worker(pending_arg);pending_worker=NULL;assert(!s_status.active&&s_owner==NULL&&live_allocations==0&&holds==0&&deletes==1);}
int main(void){
 int owner=0,foreign=0;
 assert(media_player_start(NULL,&owner)==ESP_ERR_INVALID_ARG);
 assert(media_player_start("/other/file.wav",&owner)==ESP_ERR_INVALID_ARG);
 assert(media_player_start("/assets/../file.wav",&owner)==ESP_ERR_INVALID_ARG);
 reset();assert(media_player_start("/assets/file.wav",&owner)==ESP_OK);finish();
 reset();assert(media_player_start("/assets/file.mp3",&owner)==ESP_OK);finish();
 assert(media_player_start("/sdcard/../file.wav",&owner)==ESP_ERR_INVALID_ARG);
 assert(media_player_start("/sdcard/file.wav",NULL)==ESP_ERR_INVALID_ARG);
 for(unsigned failure=1;failure<=4;failure++){
   reset();fail_allocation=failure;int result=media_player_start("/sdcard/test.wav",&owner);
   if(failure==1){assert(result==ESP_ERR_NO_MEM&&!s_status.active&&!live_allocations);}
   else{assert(result==ESP_OK);finish();assert(s_status.error==ESP_ERR_NO_MEM&&stops==0);}
 }
 reset();fail_task=true;assert(media_player_start("/sdcard/test.wav",&owner)==ESP_ERR_NO_MEM&&!s_status.active&&!live_allocations);
 reset();fail_power=true;assert(media_player_start("/sdcard/test.mp3",&owner)==ESP_OK);finish();assert(s_status.error==ESP_FAIL&&stops==0);
 reset();fail_open=true;assert(media_player_start("/sdcard/test.wav",&owner)==ESP_OK);finish();assert(s_status.error==ESP_ERR_NOT_FOUND&&stops==0);
 reset();assert(media_player_start("/sdcard/test.wav",&owner)==ESP_OK);assert(media_player_is_owned_by(&owner)&&!media_player_is_owned_by(&foreign));assert(media_player_start("/sdcard/test.wav",&foreign)==ESP_ERR_INVALID_STATE);media_player_stop(&foreign);assert(!s_stop);media_player_pause(&foreign,true);assert(!s_pause);media_player_pause(&owner,true);assert(s_pause);media_player_stop(&owner);assert(s_stop);stop_failures=2;finish();assert(stops==3&&delays==2);
 reset();play_error=ESP_FAIL;assert(media_player_start("/sdcard/test.mp3",&foreign)==ESP_OK);assert(!media_player_is_owned_by(&owner));finish();assert(s_status.error==ESP_FAIL&&stops==1);
 puts("Player startup, ownership, allocation failures and cleanup passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    body = fixture + constants + "\n" + context + "\n" + playback
    for signature in ["static void publish(", "bool media_player_is_owned_by(", "void media_player_stop(", "void media_player_pause(", "static void worker(", "esp_err_t media_player_start("]:
        body += function(signature) + "\n"
    (path / "test.c").write_text(body + tests)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
