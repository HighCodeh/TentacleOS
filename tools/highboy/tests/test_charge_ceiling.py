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

"""Exercise charge ceiling rounding, profile clamps and persistence failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]
DRIVER = ROOT / "firmware_p4/components/Drivers/bq25896"
def function(file, signature):
    source = (DRIVER / file).read_text()
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"
code = r"""
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "power_profile.h"
typedef int esp_err_t;
typedef int nvs_handle_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_TIMEOUT 3
#define BATTERY_SERVICE_LIMIT_COUNT 5
#define BATTERY_RESTORE_LOCK_MS 3000
#define CHARGE_LIMIT_NVS_NAMESPACE "battery"
#define CHARGE_LIMIT_NVS_KEY "charge_limit"
#define NVS_READWRITE 1
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define REG04_CHARGE_CURRENT 4
#define REG04_ICHG_MASK 127
static bool s_started=true;
static void *s_charge_control=(void*)1;
static atomic_uint s_charge_limit_ma=900;
static const uint16_t s_charge_limit_options[]={300,500,600,700,900};
static int failure, stopped, stored, committed, code_written;
static int xSemaphoreTake(void *m,int t){(void)m;(void)t;return failure!=1;}
static void xSemaphoreGive(void *m){(void)m;}
static int nvs_open(const char *n,int mode,int *h){(void)n;(void)mode;*h=1;return failure==2?9:0;}
static int bq25896_stop_charge(void){++stopped;return failure==3?9:0;}
static int nvs_set_u16(int h,const char *key,uint16_t v){(void)h;(void)key;assert(stopped);stored=v;return failure==4?9:0;}
static int nvs_commit(int h){(void)h;++committed;return failure==5?9:0;}
static void nvs_close(int h){(void)h;}
static int lock_driver(void){return failure==6?9:0;}
static void unlock_driver(void){}
static int pack_write_unlocked(int reg,int mask,int value){assert(reg==4 && mask==127);code_written=value;return failure==7?9:0;}
"""
code += function("battery_service.c", "static bool charge_limit_valid(")
code += function("battery_service.c", "esp_err_t battery_service_set_charge_limit(")
code += function("bq25896.c", "esp_err_t bq25896_set_profile_current_limit(")
code += r"""
int main(void){
 const int expected[]={256,448,576,640,896};
 for(int i=0;i<5;i++){
  failure=0;stopped=stored=committed=0;
  assert(battery_service_set_charge_limit(s_charge_limit_options[i])==0);
  assert(stopped==1 && committed==1 && stored==s_charge_limit_options[i]);
  assert(atomic_load(&s_charge_limit_ma)==s_charge_limit_options[i]);
  assert(bq25896_set_profile_current_limit(stored,POWER_PROFILE_CHARGE_604858_LAB)==0);
  assert(code_written*64==expected[i]);
  assert(bq25896_set_profile_current_limit(stored,POWER_PROFILE_CHARGE_604858)==0);
  assert(code_written*64<=384 && code_written*64<=stored);
 }
 for(failure=1;failure<=5;failure++){
  atomic_store(&s_charge_limit_ma,900);stopped=stored=committed=0;
  assert(battery_service_set_charge_limit(300)!=0);
  assert(atomic_load(&s_charge_limit_ma)==900);
 }
 failure=0;
 assert(battery_service_set_charge_limit(1000)==ESP_ERR_INVALID_ARG);
 assert(bq25896_set_profile_current_limit(0,POWER_PROFILE_CHARGE_604858)==ESP_ERR_INVALID_ARG);
 assert(bq25896_set_profile_current_limit(900,POWER_PROFILE_CHARGE_COUNT)==ESP_ERR_INVALID_ARG);
 for(failure=6;failure<=7;failure++)assert(bq25896_set_profile_current_limit(900,POWER_PROFILE_CHARGE_604858_LAB)!=0);
 puts("PASS: charge ceilings round down, preserve profile limits, persist only after success and propagate failures");
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "test.c").write_text((DRIVER / "battery_service.c").read_text().split("#include", 1)[0] + code)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-I" + str(DRIVER / "include"), str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
