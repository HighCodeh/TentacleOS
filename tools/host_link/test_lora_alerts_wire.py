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

"""Check the production alert adapter preserves native persistence and UI locking."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
handler=source[source.index('static uint8_t handle_alerts('):source.index('static uint8_t handle_position(')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define SPI_ID_LORACFG_ALERTS_SET 0x2D
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static bool locked,can_lock=true,enabled;
static int error,sets,inits,releases,successes,warnings;
static bool ui_acquire(void){assert(!locked);locked=can_lock;return locked;}
static void ui_release(void){assert(locked);locked=false;releases++;}
static int lora_notify_ui_init(void){assert(locked);inits++;return error;}
static int lora_notify_ui_set_enabled(bool value){assert(locked);sets++;if(!error)enabled=value;return error;}
static bool lora_notify_ui_enabled(void){assert(locked);return enabled;}
static void led_signal_info(void){successes++;}
static void led_signal_warning(void){warnings++;}
"""
checks=r"""
int main(void){
 uint8_t out=99,value=1;uint16_t length=0;
 assert(handle_alerts(0x2C,NULL,0,&out,0,&length)==SPI_STATUS_INVALID_ARG);
 value=2;assert(handle_alerts(0x2D,&value,1,&out,1,&length)==SPI_STATUS_INVALID_ARG&&sets==0);
 value=1;can_lock=false;assert(handle_alerts(0x2D,&value,1,&out,1,&length)==SPI_STATUS_BUSY&&sets==0);
 can_lock=true;assert(handle_alerts(0x2C,NULL,0,&out,1,&length)==0&&out==0&&length==1&&inits==1&&!locked);
 error=9;out=99;assert(handle_alerts(0x2D,&value,1,&out,1,&length)==SPI_STATUS_ERROR&&out==99&&!enabled&&!locked&&warnings==1&&successes==0);
 error=0;assert(handle_alerts(0x2D,&value,1,&out,1,&length)==0&&out==1&&enabled&&!locked&&successes==1&&releases==3);
 error=9;assert(handle_alerts(0x2C,NULL,0,&out,1,&length)==SPI_STATUS_ERROR&&!locked&&warnings==1);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(source.split('#include')[0]+fixture+handler+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('LoRa alert adapter locking and persistence result checks passed.')
