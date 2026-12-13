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

"""Production WAV save with filesystem, power and media-lease fault injection."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/media_player"
HARNESS = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mic_recording_store.h"
static int existing, opens, closes, removes, syncs, writes, power, storage, info, errors, failure;
static size_t bytes;
static int16_t pcm[100];
static void reset(int fault) { existing=opens=closes=removes=syncs=writes=power=storage=info=errors=0;bytes=0;failure=fault; }
const char *esp_err_to_name(int e) { (void)e;return "error"; }
int power_manager_no_sleep_acquire(void) { if(failure==1)return ESP_FAIL;power++;return ESP_OK; }
void power_manager_no_sleep_release(void) { assert(power==1);power--; }
bool vfs_sdcard_try_acquire(void) { if(failure==2)return false;storage++;return true; }
void vfs_sdcard_release(void) { assert(storage==1);storage--; }
void led_signal_info(void) { info++; }
void led_signal_error(void) { errors++; }
int mock_mkdir(const char *path,mode_t mode) { assert(storage==1&&power==1);(void)path;(void)mode;if(failure==3){errno=EIO;return -1;}return 0; }
int mock_open(const char *path,int flags,...) {
 (void)path;assert((flags&(O_EXCL|O_CREAT|O_WRONLY))==(O_EXCL|O_CREAT|O_WRONLY));opens++;
 if(failure==4){errno=EIO;return -1;}if(opens<=existing){errno=EEXIST;return -1;}return 42;
}
ssize_t mock_write(int fd,const void *data,size_t count) {
 assert(fd==42&&storage==1&&power==1);(void)data;writes++;
 if(failure==5)return 0;
 if(failure==9&&writes==1){errno=EINTR;return -1;}
 if(count>7)count=7;bytes+=count;return (ssize_t)count;
}
int mock_fsync(int fd) { assert(fd==42);syncs++;return failure==6?-1:0; }
int mock_close(int fd) { assert(fd==42&&storage==1);closes++;return failure==7?-1:0; }
int mock_unlink(const char *path) { assert(path[0]&&storage==1);removes++;return 0; }
int main(void) {
 char path[80];
 reset(0);assert(mic_recording_store_save(pcm,0,path,80)==ESP_ERR_INVALID_ARG);assert(!opens&&!power&&!storage);
 for(int fault=1;fault<=7;fault++) {
  reset(fault);memset(path,'x',80);assert(mic_recording_store_save(pcm,100,path,80)!=ESP_OK);
  assert(!path[0]&&!power&&!storage&&!info&&errors==1);
  assert(removes==(fault>=5));assert(closes==(fault>=5));
 }
 reset(0);existing=999;assert(mic_recording_store_save(pcm,100,path,80)==ESP_ERR_INVALID_STATE);assert(opens==999&&!removes&&!closes&&!info&&!path[0]);
 reset(0);existing=2;assert(mic_recording_store_save(pcm,100,path,80)==ESP_OK);assert(!strcmp(path,"/sdcard/recordings/rec_003.wav"));assert(bytes==244&&syncs==1&&closes==1&&info==1&&!removes&&!power&&!storage);
 reset(9);assert(mic_recording_store_save(pcm,100,path,80)==ESP_OK);assert(bytes==244&&info==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rec-store-") as directory:
    tmp = Path(directory)
    (tmp / "esp_err.h").write_text("#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\nconst char *esp_err_to_name(int);\n")
    (tmp / "esp_log.h").write_text("#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n")
    (tmp / "power_manager.h").write_text("int power_manager_no_sleep_acquire(void);\nvoid power_manager_no_sleep_release(void);\n")
    (tmp / "vfs_sdcard.h").write_text("#include <stdbool.h>\nbool vfs_sdcard_try_acquire(void);\nvoid vfs_sdcard_release(void);\n")
    (tmp / "led_control.h").write_text("void led_signal_info(void);\nvoid led_signal_error(void);\n")
    (tmp / "test.c").write_text(HARNESS)
    binary = tmp / "test"
    flags = ["-D"+name+"=mock_"+name for name in ("mkdir","open","write","fsync","close","unlink")]
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", *flags, "-I"+str(tmp), "-I"+str(SERVICE / "include"), str(SERVICE / "mic_recording_codec.c"), str(SERVICE / "mic_recording_store.c"), str(tmp / "test.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("Recorder save exclusivity, full directory, short writes, sync/close failures and leases passed (ASan/UBSan).")
