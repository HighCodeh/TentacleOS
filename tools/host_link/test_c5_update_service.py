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


"""Exercise the service-owned C5 update task with fake power and updater calls."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
root = ROOT / 'firmware_p4/components/Service/c5_flasher'
source = (root / 'c5_update.c').read_text()
header = (root / 'include/c5_update.h').read_text()
header = header[header.index('typedef enum'):header.index('#ifdef __cplusplus', header.index('typedef enum'))]
production = source[source.index('#define UPDATE_STACK_BYTES'):]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 257
#define ESP_ERR_INVALID_ARG 258
#define ESP_ERR_INVALID_STATE 259
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define SPI_OTA_TRANSPORT_SPI 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static void (*job)(void*);
static int task_ok=1,acquire_error,init_error,update_error,release_failures;
static unsigned acquires,releases,updates,delays,infos,warnings,errors,deletes;
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,unsigned stack,void *context,unsigned priority,void *out,unsigned core){(void)name;assert(stack==8192&&!context&&priority==5&&!out&&core==0);if(task_ok)job=fn;return task_ok;}
static int power_manager_no_sleep_acquire(void){acquires++;return acquire_error;}
static int power_manager_no_sleep_release(void){releases++;if(release_failures){release_failures--;return ESP_FAIL;}return ESP_OK;}
static int c5_flasher_init(void){return init_error;}
static int c5_flasher_update(const uint8_t *image,uint32_t size,uint8_t transport){assert(!image&&!size&&transport==0);updates++;return update_error;}
static void c5_flasher_progress(uint32_t *sent,uint32_t *total){*sent=updates?240:0;*total=updates?240:0;}
static void led_signal_info(void){infos++;}
static void led_signal_warning(void){warnings++;}
static void led_signal_error(void){errors++;}
static const char *esp_err_to_name(int error){(void)error;return "fake";}
static void vTaskDelete(void *handle){assert(!handle);deletes++;}
static void vTaskDelay(unsigned delay);
"""
checks = r"""
static void vTaskDelay(unsigned delay){assert(delay==1000);c5_update_snapshot_t snapshot;c5_update_get(&snapshot);assert(snapshot.is_active&&snapshot.state==C5_UPDATE_RELEASING);uint32_t generation;assert(c5_update_start(&generation)==ESP_ERR_INVALID_STATE);delays++;}
static void reset(void){s_snapshot=(c5_update_snapshot_t){0};job=NULL;task_ok=1;acquire_error=init_error=update_error=release_failures=0;acquires=releases=updates=delays=infos=warnings=errors=deletes=0;}
static c5_update_snapshot_t finish(void){assert(job);job(NULL);c5_update_snapshot_t snapshot;c5_update_get(&snapshot);assert(!snapshot.is_active&&deletes==1);return snapshot;}
int main(void){
 reset();assert(c5_update_start(NULL)==ESP_ERR_INVALID_ARG&&!job);
 uint32_t generation=99;
 task_ok=0;assert(c5_update_start(&generation)==ESP_ERR_NO_MEM&&!generation&&!acquires&&errors==1);assert(s_snapshot.state==C5_UPDATE_ERROR&&!s_snapshot.is_active);
 task_ok=1;assert(c5_update_start(&generation)==ESP_OK&&generation==2);uint32_t another;assert(c5_update_start(&another)==ESP_ERR_INVALID_STATE&&!another);assert(finish().state==C5_UPDATE_COMPLETE&&updates==1&&releases==1&&infos==1);
 reset();acquire_error=ESP_FAIL;assert(c5_update_start(&generation)==ESP_OK);assert(finish().result==ESP_FAIL&&!updates&&!releases&&errors==1);
 reset();init_error=ESP_FAIL;assert(c5_update_start(&generation)==ESP_OK);assert(finish().state==C5_UPDATE_ERROR&&!updates&&releases==1);
 reset();update_error=ESP_FAIL;assert(c5_update_start(&generation)==ESP_OK);assert(finish().result==ESP_FAIL&&updates==1&&releases==1);
 reset();release_failures=2;assert(c5_update_start(&generation)==ESP_OK);c5_update_snapshot_t snapshot=finish();assert(snapshot.state==C5_UPDATE_COMPLETE&&delays==2&&warnings==1&&updates==1&&releases==3);assert(snapshot.sent==240&&snapshot.total==240);
 c5_update_snapshot_t again;c5_update_get(&again);assert(again.generation==snapshot.generation&&again.state==snapshot.state);assert(c5_update_start(&generation)==ESP_OK&&generation==2);
 puts("C5 update task admission, power failures, retained results and cleanup retry passed");
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-c5-service-') as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include', 1)[0]+fixture+header+production+checks)
    subprocess.run(['cc','-std=c11','-fsanitize=address,undefined','-g',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
