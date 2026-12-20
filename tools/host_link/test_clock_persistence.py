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

"""Exercise the production clock with explicit NVS/clock fakes; no host clock writes."""
from pathlib import Path
import os
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
service=ROOT/"firmware_p4/components/Service/sys_time"
source=service/"sys_time.c"
notice=source.read_text().split("#include",1)[0]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "sys_time.h"
#include "nvs.h"
static int fail_at,calls,closed,set_calls;
static bool fail_clock,overlap_clock,overlap_commit,fail_saved;
static time_t current_epoch=2000000000;
static time_t fixture_time(time_t *out){if(out)*out=current_epoch;return current_epoch;}
static int fixture_settimeofday(const struct timeval *value,const void *zone){
 (void)zone;set_calls++;
 if(overlap_clock)assert(sys_time_set(2000000001,SYS_TIME_SOURCE_HOST)==ESP_ERR_INVALID_STATE);
 if(fail_clock)return -1;
 current_epoch=value->tv_sec;return 0;
}
static int result(void){return ++calls==fail_at?257:0;}
int nvs_open(const char *s,int mode,nvs_handle_t *h){assert(!strcmp(s,"systime"));assert(mode==0||mode==1);*h=7;return result();}
int nvs_set_u64(nvs_handle_t h,const char *key,uint64_t value){assert(h==7&&value==2000000000&&!strcmp(key,"last_epoch"));return result();}
int nvs_get_u64(nvs_handle_t h,const char *key,uint64_t *value){assert(h==7&&!strcmp(key,"last_epoch"));*value=2000000000;return fail_saved?257:0;}
int nvs_set_u8(nvs_handle_t h,const char *key,uint8_t value){assert(h==7&&value==SYS_TIME_SOURCE_HOST&&!strcmp(key,"last_src"));return result();}
int nvs_commit(nvs_handle_t h){assert(h==7);if(overlap_commit)assert(sys_time_set(2000000001,SYS_TIME_SOURCE_HOST)==ESP_ERR_INVALID_STATE);return result();}
void nvs_close(nvs_handle_t h){assert(h==7);closed++;}
#define settimeofday fixture_settimeofday
#define time fixture_time
#include PRODUCTION_SOURCE
#undef settimeofday
#undef time
"""
test=r"""
int main(void){
 sys_time_init();assert(current_epoch==2000000000);assert(sys_time_state()==SYS_TIME_STATE_ESTIMATED);
 assert(sys_time_source()==SYS_TIME_SOURCE_NONE);assert(!strcmp(getenv("TZ"),"UTC0"));
 for(fail_at=0;fail_at<=4;fail_at++){
  calls=closed=0;
  assert(sys_time_persist(2000000000,2)==(fail_at?257:0));
  assert(calls==(fail_at?fail_at:4));
  assert(closed==(fail_at==1?0:1));
 }
 calls=closed=set_calls=0;fail_at=0;
 assert(sys_time_set(1,SYS_TIME_SOURCE_HOST)==ESP_ERR_INVALID_ARG);
 assert(sys_time_set(2000000000,SYS_TIME_SOURCE_NONE)==ESP_ERR_INVALID_ARG);
 assert(sys_time_set(2000000000,(sys_time_source_t)99)==ESP_ERR_INVALID_ARG);
 assert(calls==0&&set_calls==0);
 fail_clock=true;assert(sys_time_set(2000000000,SYS_TIME_SOURCE_HOST)==ESP_FAIL);
 assert(calls==0&&sys_time_state()==SYS_TIME_STATE_ESTIMATED);fail_clock=false;
 overlap_clock=overlap_commit=true;
 assert(sys_time_set(2000000000,SYS_TIME_SOURCE_HOST)==ESP_OK);
 assert(sys_time_state()==SYS_TIME_STATE_SYNCED&&sys_time_source()==SYS_TIME_SOURCE_HOST);
 overlap_clock=overlap_commit=false;
 for(fail_at=1;fail_at<=4;fail_at++){
  calls=closed=0;assert(sys_time_set(2000000000,SYS_TIME_SOURCE_HOST)==257);
  assert(sys_time_state()==SYS_TIME_STATE_SYNCED&&current_epoch==2000000000);
 }
 fail_at=0;calls=0;assert(sys_time_set(2000000000,SYS_TIME_SOURCE_HOST)==ESP_OK);
 char utc[32],local[32];assert(sys_time_format(utc,sizeof(utc),"%F %T"));
 assert(sys_time_format_local(local,sizeof(local),"%F %T"));assert(!strcmp(utc,local));
 setenv("TZ","LCL3",1);tzset();assert(sys_time_format_local(local,sizeof(local),"%F %T"));assert(strcmp(utc,local));
 char same[32];assert(sys_time_format(same,sizeof(same),"%F %T"));assert(!strcmp(utc,same));
 assert(sys_time_now()==2000000000);
 assert(!sys_time_format(NULL,32,"%F"));assert(!sys_time_format(same,0,"%F"));assert(!sys_time_format(same,sizeof(same),NULL));
 assert(!sys_time_format_local(NULL,32,"%F"));assert(!sys_time_format_local(same,0,"%F"));assert(!sys_time_format_local(same,sizeof(same),NULL));
 fail_saved=true;calls=0;sys_time_init();assert(current_epoch==sys_time_build_epoch());assert(sys_time_state()==SYS_TIME_STATE_ESTIMATED);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-clock-") as directory:
    path=Path(directory)
    (path/"esp_err.h").write_text(notice+"#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_ARG 0x102\n#define ESP_ERR_INVALID_STATE 0x103\n")
    (path/"esp_log.h").write_text(notice+"#pragma once\n#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (path/"nvs.h").write_text(notice+"#pragma once\n#include <stdint.h>\ntypedef int nvs_handle_t;\n#define NVS_READONLY 0\n#define NVS_READWRITE 1\nint nvs_open(const char *,int,nvs_handle_t *);\nint nvs_set_u64(nvs_handle_t,const char *,uint64_t);\nint nvs_get_u64(nvs_handle_t,const char *,uint64_t *);\nint nvs_set_u8(nvs_handle_t,const char *,uint8_t);\nint nvs_commit(nvs_handle_t);\nvoid nvs_close(nvs_handle_t);\n")
    (path/"test.c").write_text(notice+fixture+test)
    subprocess.run([os.environ.get("CC","cc"),"-std=gnu11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all","-I"+str(path),"-I"+str(service/"include"),'-DPRODUCTION_SOURCE="'+str(source)+'"',str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True,timeout=10)
print("Clock: actual UTC/local formatting, source validation, overlapping setters, NVS/clock failures and boot baseline passed.")
