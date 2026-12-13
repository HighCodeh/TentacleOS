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

"""Validate production Motion host session with sensor/task fakes."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/host_link/host_link_motion.c").read_text()
source=re.sub(r'^#include .+$','',source,flags=re.M)
header=(ROOT/"firmware_p4/components/Service/imu/include/imu_motion.h").read_text()
structure=header[header.index("typedef struct"):header.index("esp_err_t imu_motion_start")]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>
#include <string.h>
typedef int esp_err_t;
typedef uint32_t TickType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define ESP_OK 0
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_STATE 0x103
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define ESP_LOGE(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGI(tag,...) ((void)(tag))
enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};
enum {SPI_ID_HOST_MOTION_START=0x7f,SPI_ID_HOST_MOTION_STATUS,SPI_ID_HOST_MOTION_STOP,SPI_ID_HOST_MOTION_CONTROL};
/* STRUCTURE */
static void (*task)(void*);
static int fail_task,start_error,stop_retries,starts,stops,requests,mode;
static uint32_t ticks;
static imu_motion_snapshot_t sensor;
bool host_motion_is_active(void);
void host_motion_stop(void);
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static uint32_t xTaskGetTickCount(void){return ticks;}
static int64_t esp_timer_get_time(void){return (int64_t)ticks*1000;}
static void vTaskDeleteWithCaps(void *arg){assert(!host_motion_is_active());}
static void vTaskDelay(uint32_t delay){assert(host_motion_is_active());ticks+=delay;if(mode==0)host_motion_stop();else ticks+=10000;}
static int xTaskCreatePinnedToCoreWithCaps(void(*entry)(void*),const char *name,unsigned stack,void *arg,unsigned priority,void *handle,int core,unsigned caps){assert(stack==4096&&caps==3&&core==0);task=entry;return !fail_task;}
static int imu_motion_start(void){starts++;if(!start_error){memset(&sensor,0,sizeof(sensor));sensor.running=true;sensor.samples=10;sensor.sample_us=1000;sensor.temperature=24.5f;}return start_error;}
static int imu_motion_stop(void){stops++;assert(host_motion_is_active());if(stop_retries){stop_retries--;return ESP_ERR_TIMEOUT;}sensor.running=false;return 0;}
static void imu_motion_snapshot(imu_motion_snapshot_t *out){*out=sensor;}
static void imu_motion_request(bool calibrate){requests+=calibrate?2:1;}
/* SOURCE */
static uint32_t start(void){uint8_t out[124];uint16_t length;assert(host_motion_handle(SPI_ID_HOST_MOTION_START,NULL,0,out,124,&length)==0&&length==4);uint32_t id;memcpy(&id,out,4);return id;}
int main(void){
 uint8_t out[124],control[5];uint16_t length;
 fail_task=1;assert(host_motion_handle(SPI_ID_HOST_MOTION_START,NULL,0,out,124,&length)==SPI_STATUS_ERROR&&!s_pending);fail_task=0;
 uint32_t id=start();assert(host_motion_handle(SPI_ID_HOST_MOTION_START,NULL,0,out,124,&length)==SPI_STATUS_BUSY);
 memcpy(control,&id,4);control[4]=1;assert(host_motion_handle(SPI_ID_HOST_MOTION_CONTROL,control,5,out,124,&length)==0);
 stop_retries=2;task(NULL);assert(!s_pending&&requests==2&&stops==3);
 assert(host_motion_handle(SPI_ID_HOST_MOTION_STATUS,(uint8_t*)&id,4,out,124,&length)==0&&length==124&&!out[0]&&!out[2]);
 float temperature;memcpy(&temperature,out+116,4);assert(temperature==24.5f);
 id++;assert(host_motion_handle(SPI_ID_HOST_MOTION_STATUS,(uint8_t*)&id,4,out,124,&length)==SPI_STATUS_INVALID_ARG);
 start_error=ESP_ERR_INVALID_STATE;int before=stops;start();task(NULL);assert(!s_pending&&stops==before&&s_error==start_error);start_error=0;
 mode=1;start();task(NULL);assert(!s_pending&&s_error==ESP_ERR_TIMEOUT);mode=0;
 id=start();before=starts;host_motion_stop();task(NULL);assert(starts==before&&!s_pending);
 assert(host_motion_handle(SPI_ID_HOST_MOTION_CONTROL,control,5,out,124,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_motion_handle(SPI_ID_HOST_MOTION_STOP,NULL,0,out,123,&length)==SPI_STATUS_INVALID_ARG);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-motion-") as directory:
    p=Path(directory);(p/"test.c").write_text(fixture.replace("/* STRUCTURE */",structure).replace("/* SOURCE */",source))
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-g",str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("Motion tickets, controls, lease, rejected startup and cleanup ownership passed (sensor/task fakes)")
