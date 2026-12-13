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

"""Exercise the shared production sensor admission and failure paths."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
source=(ROOT/'firmware_p4/components/Drivers/sys_metrics/sys_metrics.c').read_text()
source=re.sub(r'^#include.*$', '', source, flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#define ESP_OK 0
#define ESP_LOGW(tag,...) ((void)(tag))
typedef void *temperature_sensor_handle_t;
typedef struct {int minimum,maximum;} temperature_sensor_config_t;
#define TEMPERATURE_SENSOR_CONFIG_DEFAULT(a,b) ((temperature_sensor_config_t){a,b})
static int installs,enables,reads,uninstalls,install_error,enable_error,read_error;
static bool reenter;
bool sys_metrics_die_temp_c(float *out);
static int temperature_sensor_install(const temperature_sensor_config_t *config,temperature_sensor_handle_t *out){
 assert(config->minimum==-10&&config->maximum==80);installs++;
 if(reenter){float nested=123;assert(!sys_metrics_die_temp_c(&nested));assert(nested==123);}
 if(install_error)return install_error;*out=(void*)1;return 0;
}
static int temperature_sensor_enable(temperature_sensor_handle_t handle){assert(handle==(void*)1);enables++;return enable_error;}
static int temperature_sensor_uninstall(temperature_sensor_handle_t handle){assert(handle==(void*)1);uninstalls++;return 0;}
static int temperature_sensor_get_celsius(temperature_sensor_handle_t handle,float *out){
 assert(handle==(void*)1);reads++;
 if(reenter){float nested=123;assert(!sys_metrics_die_temp_c(&nested));assert(nested==123);}
 if(read_error)return read_error;*out=42.5f;return 0;
}
"""
tests=r"""
static void reset(void){
 s_tsens=NULL;s_tsens_failed=false;atomic_flag_clear(&s_reading);
 installs=enables=reads=uninstalls=install_error=enable_error=read_error=0;reenter=false;
}
int main(void){
 float value=123;
 assert(!sys_metrics_die_temp_c(NULL)&&installs==0);
 reenter=true;assert(sys_metrics_die_temp_c(&value)&&value==42.5f);
 assert(sys_metrics_die_temp_c(&value));assert(installs==1&&enables==1&&reads==2);
 read_error=1;value=123;assert(!sys_metrics_die_temp_c(&value)&&value==123);
 read_error=0;assert(sys_metrics_die_temp_c(&value)&&value==42.5f);
 reset();install_error=1;value=123;assert(!sys_metrics_die_temp_c(&value)&&value==123);
 assert(!sys_metrics_die_temp_c(&value)&&installs==1&&enables==0);
 reset();enable_error=1;assert(!sys_metrics_die_temp_c(&value));
 assert(uninstalls==1&&s_tsens==NULL);assert(!sys_metrics_die_temp_c(&value)&&installs==1);
 reset();atomic_flag_test_and_set(&s_reading);assert(!sys_metrics_die_temp_c(&value)&&installs==0);
 atomic_flag_clear(&s_reading);assert(sys_metrics_die_temp_c(&value));
 puts("Shared die-temperature admission and failure paths passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(fixture+source+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
