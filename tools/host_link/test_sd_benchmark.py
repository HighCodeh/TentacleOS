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

"""Exercise real SD benchmark loops against temporary host files."""
from pathlib import Path
import subprocess
import sys
import tempfile
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools/nfc_api"))
from test_emu_tx import extract
source=(ROOT/"firmware_p4/components/Service/storage_vfs/vfs_sdcard.c").read_text()
functions="\n".join(extract(source,s) for s in ["static uint8_t benchmark_byte(", "esp_err_t vfs_sdcard_benchmark_progress("])
fixture=r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 257
#define ESP_ERR_INVALID_STATE 259
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
#define VFS_MOUNT_POINT "."
typedef bool (*vfs_sdcard_benchmark_cb_t)(uint8_t,void*);
static struct {bool mounted;} s_sdcard={true};
static bool fail_alloc,tamper,seen_end;
static int cancel_at=-1;
static int64_t now;
static int64_t esp_timer_get_time(void){now+=1000;return now;}
static void *heap_caps_malloc(size_t size,unsigned caps){assert(size==65536&&caps==3);return fail_alloc?NULL:malloc(size);}
static bool callback(uint8_t percent,void *context){
 (void)context;
 if(percent==100)seen_end=true;
 if(tamper&&percent==50){FILE *f=fopen("./.hb_bench.tmp","r+b");assert(f);fputc(0,f);fclose(f);}
 return cancel_at<0||percent<cancel_at;
}
"""
test=r"""
int main(void){
 float read_rate,write_rate;
 assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_OK);
 assert(read_rate>0&&write_rate>0&&seen_end&&access("./.hb_bench.tmp",F_OK)!=0);
 for(cancel_at=0;cancel_at<=75;cancel_at+=25){
  seen_end=false;
  assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_ERR_INVALID_STATE);
  assert(!seen_end&&read_rate==0&&write_rate==0&&access("./.hb_bench.tmp",F_OK)!=0);
 }
 cancel_at=-1;tamper=true;
 assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_FAIL);
 assert(access("./.hb_bench.tmp",F_OK)!=0);tamper=false;
 FILE *f=fopen("./.hb_bench.tmp","wb");assert(f);fputs("keep",f);fclose(f);
 assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_FAIL);
 f=fopen("./.hb_bench.tmp","rb");assert(f&&fgetc(f)=='k');fclose(f);unlink("./.hb_bench.tmp");
 fail_alloc=true;assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_ERR_NO_MEM);
 s_sdcard.mounted=false;assert(vfs_sdcard_benchmark_progress(&read_rate,&write_rate,callback,NULL)==ESP_ERR_INVALID_STATE);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-sd-bench-") as directory:
    p=Path(directory);(p/"test.c").write_text(fixture+functions+test)
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined",str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],cwd=p,check=True,timeout=20)
print("SD benchmark: verification, cancellation, PSRAM failure and existing-file preservation passed.")
