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

"""Exercise the recorder capture service with controlled I2S and power failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/media_player"
HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include "mic_recording_capture.h"
#include "mic_recording_codec.h"
static int starts, reads, stops, acquires, releases, delays, levels;
static int power_error, start_error, stop_failures, empty_reads, cancel_after;
static bool cancelled, reenter, malformed;
static int16_t pcm[80000];
static const char owner;
static void reset(void) {
 starts=reads=stops=acquires=releases=delays=levels=0;
 power_error=start_error=stop_failures=empty_reads=cancel_after=0;
 cancelled=reenter=malformed=false;
}
int power_manager_no_sleep_acquire(void) { acquires++; return power_error; }
void power_manager_no_sleep_release(void) { releases++; assert(releases<=acquires); }
const char *esp_err_to_name(int error) { (void)error; return "failure"; }
void vTaskDelay(int ticks) { assert(ticks==1 || ticks==100); delays++; }
int audio_i2s_mic_session_start(const void *token, uint32_t rate) {
 assert(token==&owner && rate==16000); starts++;
 if(reenter) { size_t got=99; assert(mic_recording_capture_run(token,pcm,1,26000,NULL,NULL,NULL,&got)==ESP_ERR_INVALID_STATE);assert(got==0); }
 return start_error;
}
int audio_i2s_mic_session_read(const void *token,int16_t *out,int count) {
 assert(token==&owner && count>0 && count<=512); reads++;
 if(malformed) return count+1;
 if(empty_reads) { empty_reads--; return 0; }
 for(int i=0;i<count;i++) out[i]=i%2 ? -1000 : 1000;
 return count;
}
int audio_i2s_mic_session_stop(const void *token) {
 assert(token==&owner);stops++;
 if(stop_failures) { stop_failures--; assert(releases==0);return ESP_ERR_TIMEOUT; }
 return start_error ? ESP_ERR_NOT_FOUND : ESP_OK;
}
static bool cancel(void *context) { assert(context==&owner);return cancelled || (cancel_after && reads>=cancel_after); }
static void level(int32_t peak,int32_t rms,void *context) {
 assert(context==&owner && peak==1000 && rms==1000);levels++;
}
static int run(size_t capacity,size_t *got) {
 return mic_recording_capture_run(&owner,pcm,capacity,26000,cancel,level,(void*)&owner,got);
}
int main(void) {
 size_t got=99;
 reset();assert(run(80001,&got)==ESP_ERR_INVALID_ARG);assert(!got&&!starts&&!acquires);
 reset();cancelled=true;assert(run(100,&got)==ESP_OK);assert(!got&&!starts&&!acquires);
 reset();power_error=ESP_ERR_INVALID_STATE;assert(run(100,&got)==power_error);assert(!starts&&!stops&&!releases);
 reset();start_error=ESP_ERR_INVALID_STATE;assert(run(100,&got)==start_error);assert(stops==1&&releases==1&&!got);
 reset();start_error=ESP_ERR_INVALID_STATE;stop_failures=2;assert(run(100,&got)==start_error);assert(stops==3&&delays==2&&releases==1&&!got);
 reset();malformed=true;assert(run(100,&got)==ESP_ERR_TIMEOUT);assert(!got&&reads==3&&releases==1);
 reset();reenter=true;assert(run(80000,&got)==ESP_OK);assert(got==80000&&reads==157&&levels==reads&&stops==1&&releases==1);assert(pcm[0]==26000&&pcm[1]==-26000);
 reset();cancel_after=1;stop_failures=3;assert(run(80000,&got)==ESP_OK);assert(got==512&&reads==1&&stops==4&&delays==3&&releases==1);
 reset();empty_reads=3;assert(run(100,&got)==ESP_ERR_TIMEOUT);assert(got==0&&reads==3&&releases==1);
 reset();empty_reads=2;assert(run(100,&got)==ESP_OK);assert(got==100&&reads==3&&levels==1&&releases==1);
 reset();assert(run(1,&got)==ESP_OK);assert(got==1&&releases==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rec-capture-") as directory:
    tmp = Path(directory)
    (tmp / "freertos").mkdir()
    (tmp / "esp_err.h").write_text("#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n#define ESP_ERR_TIMEOUT 3\n#define ESP_ERR_NOT_FOUND 4\nconst char *esp_err_to_name(int);\n")
    (tmp / "esp_log.h").write_text("#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n")
    (tmp / "freertos/FreeRTOS.h").write_text("#define pdMS_TO_TICKS(ms) (ms)\n")
    (tmp / "freertos/task.h").write_text("void vTaskDelay(int);\n")
    (tmp / "audio_i2s.h").write_text("#include <stdint.h>\nint audio_i2s_mic_session_start(const void *,uint32_t);\nint audio_i2s_mic_session_read(const void *,int16_t *,int);\nint audio_i2s_mic_session_stop(const void *);\n")
    (tmp / "power_manager.h").write_text("int power_manager_no_sleep_acquire(void);\nvoid power_manager_no_sleep_release(void);\n")
    (tmp / "test.c").write_text(HARNESS)
    binary = tmp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I"+str(tmp), "-I"+str(SERVICE / "include"), str(SERVICE / "mic_recording_codec.c"), str(SERVICE / "mic_recording_capture.c"), str(tmp / "test.c"), "-lm", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("Recorder capture ownership, cancellation, power and cleanup checks passed (ASan/UBSan).")
