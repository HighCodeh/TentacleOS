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

"""RF Audio remote supervisor with bounded fake service/task lifecycle."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_rf_audio.c').read_text()
source=re.sub(r'^#include .+$','',source,flags=re.M)
header=(ROOT/'firmware_p4/components/Service/rf_audio/include/rf_audio.h').read_text()
types=header[header.index('typedef enum'):header.index('esp_err_t rf_audio_session_start')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;typedef uint32_t TickType_t;typedef int portMUX_TYPE;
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
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};
enum {SPI_ID_SUBGHZ_AUDIO_START=0x915,SPI_ID_SUBGHZ_AUDIO_STATUS,SPI_ID_SUBGHZ_AUDIO_STOP};
"""
fakes=r"""
static void (*task)(void*);static uint32_t ticks;static int fail_task,start_error,started,stopped,busy,cleanup,cancel_at;
void host_rf_audio_stop(void);
static bool active;static const void *owner;
static void led_signal_warning(void){}static void led_signal_error(void){}
static bool host_recorder_is_active(void){return busy==4;}
static bool host_player_is_active(void){return busy==1;}static bool host_speaker_is_active(void){return busy==2;}static bool host_subghz_is_active(void){return busy==3;}
static int xTaskCreatePinnedToCoreWithCaps(void(*fn)(void*),const char*n,unsigned size,void*a,unsigned priority,void*h,int core,unsigned caps){(void)n;(void)a;(void)h;assert(size==4096&&priority==SYS_PRIO_SERVICE_LO&&core==SYS_CORE_RADIO&&caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));task=fn;return !fail_task;}
static void vTaskDeleteWithCaps(void*p){assert(!p);}
static uint32_t xTaskGetTickCount(void){return ticks;}
static void vTaskDelay(unsigned ms){ticks+=ms;if(cancel_at&&ticks>=(unsigned)cancel_at){cancel_at=0;host_rf_audio_stop();}if(cleanup&&!--cleanup)active=false;}
static esp_err_t rf_audio_session_start(const void*p,bool live){(void)live;started++;if(start_error)return start_error;assert(!active);owner=p;active=true;return 0;}
static bool rf_audio_session_is_active(const void*p){return active&&owner==p;}
static esp_err_t rf_audio_session_stop(const void*p){assert(p==owner);stopped++;cleanup=3;return 0;}
static void rf_audio_get_status(rf_audio_status_t*v){*v=(rf_audio_status_t){.active=active,.phase=active?RF_AUDIO_LISTENING:RF_AUDIO_IDLE,.received=20,.total=100,.rssi_half_dbm=-145};strcpy(v->name,"clip");}
"""
checks=r"""
int main(void){uint8_t out[96],mode=1,ticket[4];uint16_t len;
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,NULL,1,out,96,&len)==SPI_STATUS_INVALID_ARG);
 mode=2;assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==SPI_STATUS_INVALID_ARG);mode=1;
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,3,&len)==SPI_STATUS_INVALID_ARG);
 assert(!host_rf_audio_is_active());
 for(busy=1;busy<=4;busy++)assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==SPI_STATUS_BUSY);busy=0;
 fail_task=1;assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==SPI_STATUS_ERROR);assert(!host_rf_audio_is_active());fail_task=0;
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==0);memcpy(ticket,out,4);assert(len==4);
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==SPI_STATUS_BUSY);
 host_rf_audio_stop();task(NULL);assert(started==0&&!host_rf_audio_is_active());
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==0);memcpy(ticket,out,4);start_error=ESP_ERR_INVALID_STATE;task(NULL);assert(stopped==0&&!host_rf_audio_is_active());start_error=0;
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==0);memcpy(ticket,out,4);task(NULL);assert(ticks>=10000&&stopped==1&&!active&&!host_rf_audio_is_active());
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_STATUS,ticket,4,out,96,&len)==0);assert(len==96&&!out[0]);int32_t error;memcpy(&error,out+8,4);assert(error==ESP_ERR_TIMEOUT);assert(strcmp((char*)out+60,"clip")==0);assert(out[16]==20&&out[20]==100);
 ticks=0;cancel_at=100;assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_START,&mode,1,out,96,&len)==0);memcpy(ticket,out,4);task(NULL);assert(stopped==2&&!active&&!host_rf_audio_is_active());assert(ticks<10000);
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_STATUS,ticket,4,out,96,&len)==0);assert(out[1]);memcpy(&error,out+8,4);assert(error==0);
 ticket[0]++;assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_STATUS,ticket,4,out,96,&len)==SPI_STATUS_INVALID_ARG);
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_STOP,NULL,0,out,95,&len)==SPI_STATUS_INVALID_ARG);
 assert(host_rf_audio_handle(SPI_ID_SUBGHZ_AUDIO_STOP,NULL,0,out,96,&len)==0);
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-rf-remote-') as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+types+fakes+source+checks)
 subprocess.run(['cc','-std=c11','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True,timeout=10)
print('RF Audio remote: conflicts, task/start failures, pre-start cancellation, lease expiry, cleanup drain, tickets and snapshot passed.')
