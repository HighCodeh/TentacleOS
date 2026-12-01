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

import subprocess
import tempfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[3]
source=(ROOT/"firmware_p4/components/Service/storage_api/storage_init.c").read_text()
def function(signature):
    start=source.index(signature);end=source.index("{",start)+1;depth=1
    while depth:
        depth+=(source[end]=="{")-(source[end]=="}");end+=1
    return source[start:end]+"\n"
code=source.split("#include",1)[0]+r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
typedef int esp_err_t;
typedef int vfs_fd_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define VFS_INVALID_FD -1
#define VFS_O_WRONLY 1
#define VFS_O_CREAT 2
#define VFS_O_TRUNC 4
#define VFS_O_RDONLY 0
#define VFS_MAX_PATH 256
#define VFS_MOUNT_POINT "/sdcard"
#define HEALTH_CHECK_FILE ".health_check"
#define HEALTH_CHECK_DATA "OK"
#define HEALTH_CHECK_LEN 2
#define HEALTH_READ_BUF 10
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static int opens,closes,unlinks,warnings,attempt,fail_at;
static bool mounted=true,corrupt_entry,permanent,unlink_fail;
static void led_signal_warning(void) {++warnings;}
static bool storage_is_mounted(void) {return mounted;}
static int vfs_open(const char *path,int flags,int mode) {
 (void)mode;assert(!strcmp(path,"/sdcard/.health_check"));++opens;
 if(flags) {++attempt;if(corrupt_entry || permanent)return -1;}
 return 1;
}
static ssize_t vfs_write(int fd,const void *data,size_t size) {
 (void)fd;assert(size==2 && !memcmp(data,"OK",2));
 return fail_at==1 ? 1 : 2;
}
static int vfs_fsync(int fd) {(void)fd;return fail_at==2 ? ESP_FAIL : ESP_OK;}
static int vfs_close(int fd) {(void)fd;++closes;return fail_at==3 ? ESP_FAIL : ESP_OK;}
static ssize_t vfs_read(int fd,void *data,size_t size) {
 (void)fd;assert(size>=2);memcpy(data,fail_at==4 ? "NO":"OK",2);
 return fail_at==5 ? 1 : 2;
}
static int vfs_unlink(const char *path) {
 assert(!strcmp(path,"/sdcard/.health_check"));++unlinks;
 if(unlink_fail)return ESP_FAIL;
 corrupt_entry=false;return ESP_OK;
}
'''
code+=function("static esp_err_t probe_file(")+function("static esp_err_t check_health(")
code+=r'''
static void reset(void) {
 opens=closes=unlinks=warnings=attempt=fail_at=0;
 mounted=true;corrupt_entry=permanent=unlink_fail=false;
}
int main(void) {
 reset();assert(check_health()==ESP_OK && opens==2 && closes==2 && unlinks==1);
 reset();corrupt_entry=true;assert(check_health()==ESP_OK);
 assert(attempt==2 && warnings==1 && unlinks==2);
 reset();permanent=true;assert(check_health()==ESP_FAIL && attempt==2 && !warnings);
 reset();corrupt_entry=true;unlink_fail=true;
 assert(check_health()==ESP_FAIL && attempt==1 && unlinks==1);
 for(int fault=1;fault<=5;++fault) {
  reset();fail_at=fault;assert(check_health()==ESP_FAIL && attempt==2 && warnings==0);
  assert(closes==(fault>=4 ? 4 : 2));
 }
 reset();unlink_fail=true;assert(check_health()==ESP_FAIL && !warnings);
 reset();mounted=false;assert(check_health()==ESP_ERR_INVALID_STATE && !opens);
}
'''
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory);(path/"test.c").write_text(code)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=undefined",
                    str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True)
print("PASS: diagnostic-file recreation, bounded retry, write/sync/close/readback/delete failures")
