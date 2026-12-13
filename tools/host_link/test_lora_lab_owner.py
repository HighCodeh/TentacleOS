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

"""Exercise production Radio Lab ownership and failed-start cleanup without hardware."""
from pathlib import Path
import subprocess
import tempfile
import re
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/LoRa/session/lora_lab.c').read_text()
header=(root/'firmware_p4/components/Applications/LoRa/session/include/lora_lab.h').read_text()
types=header[header.index('typedef enum'):header.index('/**')]
defines='\n'.join(re.findall(r'^#define LORA_LAB_.*$',source,re.M))
body=source[source.index('esp_err_t lora_lab_start_owned'):]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
typedef int esp_err_t;
typedef void *TaskHandle_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NOT_FINISHED 3
#define ESP_ERR_NO_MEM 4
#define LORA_PROTO_NONE 0
#define pdPASS 1
#define SYS_PRIO_BACKGROUND 1
#define SYS_CORE_RADIO 0
#define pdMS_TO_TICKS(ms) (ms)
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define ESP_LOGW(tag,...) do{(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
#define esp_err_to_name(error) "mock"
static const char *TAG="LAB_TEST";
static int s_lock,s_config,s_native_owner;
static atomic_bool s_stop_requested,s_is_reserved;
static _Atomic(TaskHandle_t) s_task;
static _Atomic(const void *) s_owner;
static atomic_flag s_operation=ATOMIC_FLAG_INIT;
static int64_t s_rssi_sum;
static int reserve_error,release_error,task_ok=1,releases,reserves,other_protocol;
static bool radio_running;
static int lora_session_active(void){return other_protocol;}
static bool sx1262_is_running(void){return radio_running;}
static int lora_session_radio_reserve(void *owner){(void)owner;reserves++;return reserve_error;}
static int lora_session_radio_release(void *owner){(void)owner;releases++;return release_error;}
static void lab_task(void *arg){(void)arg;}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,int size,void *arg,int priority,TaskHandle_t *out,int core){(void)fn;(void)name;(void)size;(void)arg;(void)priority;(void)core;if(task_ok)*out=(void*)1;return task_ok;}
static void vTaskDelay(int ticks){(void)ticks;}
"""
state=r"""
static lora_lab_snapshot_t s_snapshot;
static void snapshot_set_failure(int error){s_snapshot.state=LORA_LAB_FAILED;s_snapshot.error=error;}
"""
checks=r"""
int main(void){
 int owner_a=0,owner_b=0;bool owned=true;
 assert(lora_lab_start_owned(1,&owner_a,&owned)==ESP_ERR_INVALID_ARG&&!owned);
 reserve_error=9;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==9&&!owned&&!lora_lab_active());reserve_error=0;
 task_ok=0;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==ESP_ERR_NO_MEM&&!owned&&!lora_lab_active());
 release_error=9;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==ESP_ERR_NO_MEM&&owned&&lora_lab_active());
 int before=releases;assert(lora_lab_stop_owned(&owner_b)==ESP_ERR_INVALID_STATE&&releases==before);
 assert(lora_lab_stop_owned(&owner_a)==9&&lora_lab_active());release_error=0;assert(lora_lab_stop_owned(&owner_a)==0&&!lora_lab_active());
 task_ok=1;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==0&&owned);
 before=reserves;assert(lora_lab_start_owned(915000000,&owner_b,&owned)==ESP_ERR_INVALID_STATE&&!owned&&reserves==before);
 s_snapshot.rx_packets=8;assert(lora_lab_reset_owned(&owner_b)==ESP_ERR_INVALID_STATE&&s_snapshot.rx_packets==8);
 assert(lora_lab_reset_owned(&owner_a)==0&&!s_snapshot.rx_packets);
 assert(lora_lab_stop_owned(&owner_b)==ESP_ERR_INVALID_STATE&&!s_stop_requested);
 assert(lora_lab_stop_owned(&owner_a)==ESP_ERR_NOT_FINISHED&&s_stop_requested&&lora_lab_active());
 assert(lora_lab_reset_owned(&owner_a)==ESP_ERR_INVALID_STATE);
 s_is_reserved=false;s_task=NULL;before=releases;
 assert(lora_lab_active());assert(lora_lab_stop_owned(&owner_a)==0&&!lora_lab_active()&&releases==before);
 assert(lora_lab_stop_owned(&owner_a)==0);assert(lora_lab_start(433920000)==0);lora_lab_reset_stats();
 assert(lora_lab_stop_owned(&owner_a)==ESP_ERR_INVALID_STATE);s_task=NULL;s_is_reserved=false;lora_lab_stop();assert(!lora_lab_active());
 other_protocol=1;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==ESP_ERR_INVALID_STATE);
 other_protocol=0;radio_running=true;assert(lora_lab_start_owned(433920000,&owner_a,&owned)==ESP_ERR_INVALID_STATE);
 atomic_flag_test_and_set(&s_operation);assert(lora_lab_stop_owned(&owner_a)==ESP_ERR_INVALID_STATE);atomic_flag_clear(&s_operation);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include')[0]+fixture+types+state+defines+'\n'+body+checks)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('Radio Lab ownership and cleanup checks passed.')
