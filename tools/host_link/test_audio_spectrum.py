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

"""Production remote spectrum worker with explicit driver/task/DSP fakes."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/host_link/host_link_audio_spectrum.c").read_text()
source=re.sub(r'^#include .+$','',source,flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef uint32_t TickType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define AUDIO_SPECTRUM_MATH_BANDS 24
#define AUDIO_SPECTRUM_MATH_SAMPLES 512
#define AUDIO_SPECTRUM_MATH_RATE 16000
#define ESP_LOGE(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGI(tag,...) ((void)(tag))
enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};
enum {SPI_ID_AUDIO_SPECTRUM_START=0xA24,SPI_ID_AUDIO_SPECTRUM_STATUS,SPI_ID_AUDIO_SPECTRUM_STOP};
typedef struct {int dummy;} audio_spectrum_math_t;
typedef struct {float bands[24];float peak_db;bool is_clipped;} audio_spectrum_math_frame_t;
static int fail_task,fail_alloc,fail_math,start_error,stop_retries,read_fail,processed,started,lease_mode;
static uint32_t ticks;
static void (*task)(void*);
bool host_audio_spectrum_is_active(void);
void host_audio_spectrum_stop(void);
static void led_signal_error(void){}
static void led_signal_warning(void){}
static void led_signal_info(void){}
static uint32_t xTaskGetTickCount(void){return ticks;}
static void vTaskDelay(uint32_t delay){assert(host_audio_spectrum_is_active());ticks+=delay;}
static void vTaskDeleteWithCaps(void *unused){assert(!host_audio_spectrum_is_active());}
static int xTaskCreatePinnedToCoreWithCaps(void(*entry)(void*),const char *name,unsigned stack,void *arg,unsigned priority,void *handle,int core,unsigned caps){assert(stack==8192&&core==0&&caps==3);task=entry;return !fail_task;}
static void *heap_caps_malloc(size_t bytes,int caps){assert(caps==3);return fail_alloc?NULL:malloc(bytes);}
static int audio_spectrum_math_create(audio_spectrum_math_t **out){*out=NULL;if(fail_math)return fail_math;*out=malloc(sizeof(**out));return 0;}
static void audio_spectrum_math_destroy(audio_spectrum_math_t *ctx){free(ctx);}
static int audio_spectrum_math_process(audio_spectrum_math_t *ctx,const int16_t *samples,audio_spectrum_math_frame_t *out){assert(ctx);memset(out,0,sizeof(*out));out->peak_db=-12.34f;out->bands[0]=.5f;processed++;host_audio_spectrum_stop();return 0;}
static int audio_i2s_mic_session_start(const void *owner,uint32_t rate){assert(owner&&rate==16000);started++;if(lease_mode)ticks+=10001;return start_error;}
static int audio_i2s_mic_session_read(const void *owner,int16_t *samples,int count){assert(owner);if(read_fail)return 0;memset(samples,0,count*sizeof(*samples));return count;}
static int audio_i2s_mic_session_stop(const void *owner){assert(owner);if(stop_retries){assert(host_audio_spectrum_is_active());stop_retries--;return ESP_ERR_INVALID_STATE;}return start_error==ESP_ERR_INVALID_STATE?ESP_ERR_NOT_FOUND:0;}
/* SOURCE */
static uint32_t start(void){uint8_t out[62];uint16_t length;assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_START,NULL,0,out,sizeof(out),&length)==SPI_STATUS_OK&&length==4);uint32_t id;memcpy(&id,out,4);assert(id);return id;}
int main(void){
 uint8_t out[62];uint16_t length;
 fail_task=1;assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_START,NULL,0,out,62,&length)==SPI_STATUS_ERROR&&!s_pending);fail_task=0;
 uint32_t id=start();assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_START,NULL,0,out,62,&length)==SPI_STATUS_BUSY);
 stop_retries=2;task(NULL);assert(!s_pending&&processed==1&&!stop_retries);
 assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_STATUS,(uint8_t*)&id,4,out,62,&length)==0&&length==62&&out[0]==0&&out[1]==1);
 uint16_t band;memcpy(&band,out+14,2);assert(band==500);
 id++;assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_STATUS,(uint8_t*)&id,4,out,62,&length)==SPI_STATUS_INVALID_ARG);
 for(int scenario=0;scenario<5;scenario++){
 fail_math=scenario==0?ESP_ERR_NO_MEM:0;fail_alloc=scenario==1;start_error=scenario==2?ESP_ERR_INVALID_STATE:0;read_fail=scenario==3;lease_mode=scenario==4;
 start();task(NULL);assert(!s_pending);assert(s_error==(scenario<2?ESP_ERR_NO_MEM:scenario==2?ESP_ERR_INVALID_STATE:ESP_ERR_TIMEOUT));
 }
 fail_math=fail_alloc=start_error=read_fail=lease_mode=0;
 id=start();int before=started;host_audio_spectrum_stop();task(NULL);assert(started==before&&!s_pending);
 assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_STOP,NULL,0,out,61,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_audio_spectrum_handle(SPI_ID_AUDIO_SPECTRUM_STOP,NULL,0,out,62,&length)==0&&!out[0]);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-audio-spectrum-") as directory:
    p=Path(directory);(p/"test.c").write_text(fixture.replace("/* SOURCE */",source))
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-g",str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("Remote spectrum tickets, PSRAM failures, lease expiry and retained cleanup passed (driver/task fakes)")
