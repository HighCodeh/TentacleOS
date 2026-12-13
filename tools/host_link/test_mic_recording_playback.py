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

"""Production recorder playback with cancellation and speaker-cleanup fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/media_player"
HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include "mic_recording_playback.h"
static int starts,writes,stops,power,releases,delays,events,errors;
static int power_error,start_error,stop_failures,write_result,cancel_after;
static bool cancelled,reenter;
static size_t position,total;
static uint32_t last_repeat;
static int16_t pcm[1025];
static void reset(void) {
 starts=writes=stops=power=releases=delays=events=errors=0;
 power_error=start_error=stop_failures=cancel_after=0;write_result=512;
 cancelled=reenter=false;position=total=last_repeat=0;
}
int power_manager_no_sleep_acquire(void) { if(power_error)return power_error;power++;return ESP_OK; }
void power_manager_no_sleep_release(void) { assert(power==1);power--;releases++; }
const char *esp_err_to_name(int e) { (void)e;return "error"; }
void led_signal_error(void) { errors++; }
void vTaskDelay(int ticks) { assert(ticks==100&&power==1);delays++; }
int audio_i2s_stream_start(uint32_t rate) {
 assert(rate==16000);starts++;
 if(reenter)assert(mic_recording_playback_run(pcm,1,false,NULL,NULL,NULL)==ESP_ERR_INVALID_STATE);
 return start_error;
}
int audio_i2s_stream_write(const int16_t *data,int count) {
 assert(data>=pcm&&data<pcm+1025&&count>0&&count<=512);writes++;
 if(write_result!=512)return write_result;
 total+=(size_t)count;return count;
}
int audio_i2s_stream_stop_checked(void) { stops++;assert(power==1);if(stop_failures){stop_failures--;return ESP_ERR_TIMEOUT;}return ESP_OK; }
static bool cancel(void *context) { assert(context==pcm);return cancelled||(cancel_after&&writes>=cancel_after); }
static void progress(size_t pos,uint32_t repeats,void *context) { assert(context==pcm);events++;position=pos;last_repeat=repeats; }
static int run(bool loop) { return mic_recording_playback_run(pcm,1025,loop,cancel,progress,pcm); }
int main(void) {
 reset();assert(mic_recording_playback_run(pcm,1,true,NULL,NULL,NULL)==ESP_ERR_INVALID_ARG);assert(!starts&&!power);
 assert(mic_recording_playback_run(pcm,80001,false,NULL,NULL,NULL)==ESP_ERR_INVALID_ARG);
 reset();cancelled=true;assert(run(false)==ESP_OK);assert(!starts&&!power&&!stops);
 reset();power_error=ESP_FAIL;assert(run(false)==ESP_FAIL);assert(!starts&&!stops&&!releases);
 reset();start_error=ESP_ERR_INVALID_STATE;assert(run(false)==start_error);assert(starts==1&&!stops&&releases==1);
 reset();reenter=true;assert(run(false)==ESP_OK);assert(writes==3&&position==1025&&total==1025&&events==3&&last_repeat==0&&stops==1&&releases==1);
 reset();cancel_after=1;stop_failures=3;assert(run(false)==ESP_OK);assert(writes==1&&position==512&&stops==4&&delays==3&&releases==1);
 reset();cancel_after=5;assert(run(true)==ESP_OK);assert(writes==5&&last_repeat==1&&position==1024&&stops==1);
 for(int result=-1;result<=1;result++) { reset();write_result=result;assert(run(false)==ESP_FAIL);assert(writes==1&&stops==1&&releases==1&&errors==1);assert(events==(result>0)); }
 reset();write_result=513;assert(run(false)==ESP_FAIL);assert(!events&&stops==1);
 reset();assert(run(false)==ESP_OK);assert(releases==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rec-playback-") as directory:
    tmp = Path(directory)
    (tmp / "freertos").mkdir()
    (tmp / "esp_err.h").write_text("#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n#define ESP_ERR_TIMEOUT 3\nconst char *esp_err_to_name(int);\n")
    (tmp / "esp_log.h").write_text("#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n")
    (tmp / "freertos/FreeRTOS.h").write_text("#define pdMS_TO_TICKS(ms) (ms)\n")
    (tmp / "freertos/task.h").write_text("void vTaskDelay(int);\n")
    (tmp / "audio_i2s.h").write_text("#include <stdint.h>\nint audio_i2s_stream_start(uint32_t);\nint audio_i2s_stream_write(const int16_t *,int);\nint audio_i2s_stream_stop_checked(void);\n")
    (tmp / "power_manager.h").write_text("int power_manager_no_sleep_acquire(void);\nvoid power_manager_no_sleep_release(void);\n")
    (tmp / "led_control.h").write_text("void led_signal_error(void);\n")
    (tmp / "test.c").write_text(HARNESS)
    binary = tmp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I"+str(tmp), "-I"+str(SERVICE / "include"), str(SERVICE / "mic_recording_playback.c"), str(tmp / "test.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("Recorder playback cancellation, loops, progress, failed writes and cleanup passed (ASan/UBSan).")
