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

"""Exercise checked clock NVS persistence without changing the host clock."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/sys_time/sys_time.c").read_text()
function=source[source.index("static esp_err_t sys_time_persist("):source.index("static time_t sys_time_build_epoch(")]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <time.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
typedef int sys_time_source_t;
#define ESP_OK 0
#define NVS_READWRITE 1
#define SYS_TIME_NVS_NS "systime"
#define SYS_TIME_NVS_KEY_EPOCH "last_epoch"
#define SYS_TIME_NVS_KEY_SRC "last_src"
static int fail_at,calls,closed;
static int result(void){return ++calls==fail_at?257:0;}
static int nvs_open(const char *s,int mode,nvs_handle_t *h){*h=7;return result();}
static int nvs_set_u64(nvs_handle_t h,const char *key,uint64_t value){assert(h==7&&value==2000000000);return result();}
static int nvs_set_u8(nvs_handle_t h,const char *key,uint8_t value){assert(h==7&&value==2);return result();}
static int nvs_commit(nvs_handle_t h){assert(h==7);return result();}
static void nvs_close(nvs_handle_t h){assert(h==7);closed++;}
"""
test=r"""
int main(void){
 for(fail_at=0;fail_at<=4;fail_at++){
  calls=closed=0;
  assert(sys_time_persist(2000000000,2)==(fail_at?257:0));
  assert(calls==(fail_at?fail_at:4));
  assert(closed==(fail_at==1?0:1));
 }
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-clock-") as directory:
    path=Path(directory)
    (path/"test.c").write_text(fixture+function+test)
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True,timeout=10)
print("Clock persistence: open/write/commit failures and handle cleanup passed.")
