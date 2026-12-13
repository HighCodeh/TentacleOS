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

"""Production recorder supervisor with deterministic service/task fakes."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_recorder.c').read_text()
source=re.sub(r'^#include .+$','',source,flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;typedef uint32_t TickType_t;typedef int portMUX_TYPE;
#define ESP_OK 0
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define MIC_RECORDING_CODEC_MAX_SAMPLES 80000
#define MIC_RECORDING_CODEC_TARGET_MIN 16000
#define MIC_RECORDING_STORE_PATH_SIZE 80
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define SYS_PRIO_SERVICE_LO 1
#define SYS_CORE_RADIO 0
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
enum { SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_BUSY,SPI_STATUS_ERROR,SPI_STATUS_UNSUPPORTED };
enum { SPI_ID_AUDIO_RECORDER_OPEN=0xa28,SPI_ID_AUDIO_RECORDER_RECORD,SPI_ID_AUDIO_RECORDER_PLAY,SPI_ID_AUDIO_RECORDER_SAVE,SPI_ID_AUDIO_RECORDER_STOP,SPI_ID_AUDIO_RECORDER_STATUS,SPI_ID_AUDIO_RECORDER_CLOSE };
typedef struct {size_t count;bool acquired;int16_t pcm[2];} mic_recording_buffer_t;
static int fail_task,fail_alloc,busy,scenario,stage,created,retired,recorded,played,saved;
static uint32_t ticks,ticket;
static void (*task)(void*);
void host_recorder_stop(void);
bool host_recorder_is_active(void);
uint8_t host_recorder_handle(uint16_t,const uint8_t*,uint16_t,uint8_t*,uint16_t,uint16_t*);
static bool host_audio_spectrum_is_active(void){return busy==1;}
static bool host_player_is_active(void){return busy==2;}
static bool host_speaker_is_active(void){return busy==3;}
static bool host_rf_audio_is_active(void){return busy==4;}
static void led_signal_error(void){}
static void led_signal_warning(void){}
static uint32_t xTaskGetTickCount(void){return ticks;}
static void vTaskDelay(uint32_t delay);
static void vTaskDelete(void *arg){assert(!host_recorder_is_active());}
static int xTaskCreatePinnedToCore(void(*entry)(void*),const char*name,unsigned stack,void*arg,unsigned priority,void*handle,int core){assert(stack==8192&&core==0);task=entry;return !fail_task;}
static int mic_recording_buffer_create(mic_recording_buffer_t **out){*out=NULL;if(fail_alloc)return ESP_ERR_NO_MEM;*out=calloc(1,sizeof(**out));created++;return 0;}
static int mic_recording_buffer_acquire(mic_recording_buffer_t *b){assert(!b->acquired);b->acquired=true;return 0;}
static void mic_recording_buffer_release(mic_recording_buffer_t *b){assert(b->acquired);b->acquired=false;}
static void mic_recording_buffer_retire(mic_recording_buffer_t *b){if(b){assert(!b->acquired);retired++;free(b);}}
static size_t mic_recording_buffer_count(mic_recording_buffer_t *b){assert(b->acquired);return b->count;}
static int mic_recording_buffer_set_count(mic_recording_buffer_t *b,size_t n){assert(b->acquired);b->count=n;return 0;}
static int16_t *mic_recording_buffer_samples(mic_recording_buffer_t *b){assert(b->acquired);return b->pcm;}
static int mic_recording_capture_run(const void*owner,int16_t*pcm,size_t count,int target,bool(*cancel)(void*),void(*level)(int32_t,int32_t,void*),void*ctx,size_t*out){
 assert(owner&&pcm&&count==80000&&target==26200);recorded++;level(300,100,ctx);
 if(scenario==2){ticks+=10001;assert(cancel(ctx));}else assert(!cancel(ctx));*out=100;return 0;
}
static int mic_recording_playback_run(const int16_t*pcm,size_t count,bool loop,bool(*cancel)(void*),void(*progress)(size_t,uint32_t,void*),void*ctx){assert(count==100&&loop&&!cancel(ctx));played++;progress(100,2,ctx);return 0;}
static int mic_recording_store_save(const int16_t*pcm,size_t count,char*path,size_t cap){assert(count==100&&cap==80);saved++;strcpy(path,"/sdcard/recordings/rec_001.wav");return 0;}
/* SOURCE */
static int command(uint16_t op,int option,uint8_t *out){uint8_t data[5];memcpy(data,&ticket,4);data[4]=(uint8_t)option;uint16_t len;return host_recorder_handle(op,data,option<0?4:5,out,112,&len);}
static void vTaskDelay(uint32_t delay){
 ticks+=delay;assert(host_recorder_is_active());uint8_t out[112];
 if(scenario==0)return;
 if(stage==0){assert(command(SPI_ID_AUDIO_RECORDER_PLAY,1,out)==SPI_STATUS_BUSY);assert(command(SPI_ID_AUDIO_RECORDER_RECORD,3,out)==0);assert(command(SPI_ID_AUDIO_RECORDER_RECORD,3,out)==SPI_STATUS_BUSY);}
 else if(stage==1){assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0);assert(out[8]==100&&out[20]==44&&out[21]==1);assert(command(SPI_ID_AUDIO_RECORDER_PLAY,1,out)==0);}
 else if(stage==2){assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0);assert(out[12]==100&&out[16]==2);assert(command(SPI_ID_AUDIO_RECORDER_SAVE,-1,out)==0);}
 else {assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0);assert(!strcmp((char*)out+28,"/sdcard/recordings/rec_001.wav"));assert(command(SPI_ID_AUDIO_RECORDER_CLOSE,-1,out)==0);}
 stage++;
}
static void open_session(void){uint8_t out[112];uint16_t len;assert(host_recorder_handle(SPI_ID_AUDIO_RECORDER_OPEN,NULL,0,out,112,&len)==0&&len==4);memcpy(&ticket,out,4);assert(ticket);stage=0;ticks=0;}
int main(void){
 uint8_t out[112];uint16_t len;
 for(busy=1;busy<=4;busy++)assert(host_recorder_handle(SPI_ID_AUDIO_RECORDER_OPEN,NULL,0,out,112,&len)==SPI_STATUS_BUSY);busy=0;
 fail_task=1;assert(host_recorder_handle(SPI_ID_AUDIO_RECORDER_OPEN,NULL,0,out,112,&len)==SPI_STATUS_ERROR&&!host_recorder_is_active());fail_task=0;
 open_session();assert(command(SPI_ID_AUDIO_RECORDER_RECORD,0,out)==SPI_STATUS_INVALID_ARG);assert(command(SPI_ID_AUDIO_RECORDER_PLAY,2,out)==SPI_STATUS_INVALID_ARG);host_recorder_stop();task(NULL);assert(!created&&!host_recorder_is_active());
 fail_alloc=1;open_session();task(NULL);assert(!created&&!host_recorder_is_active());assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0&&out[4]==1&&out[5]==1);fail_alloc=0;
 scenario=1;open_session();task(NULL);assert(recorded==1&&played==1&&saved==1&&created==retired&&!host_recorder_is_active());
 scenario=0;open_session();task(NULL);assert(created==retired&&command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0&&out[4]==7&&out[5]==1);
 scenario=2;open_session();task(NULL);assert(created==retired&&!host_recorder_is_active());assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==0&&out[4]==7&&out[8]==100);
 ticket++;assert(command(SPI_ID_AUDIO_RECORDER_STATUS,-1,out)==SPI_STATUS_INVALID_ARG);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-recorder-remote-') as directory:
    tmp=Path(directory);c=tmp/'test.c';c.write_text(fixture.replace('/* SOURCE */',source));binary=tmp/'test'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Wno-unused-parameter','-fsanitize=address,undefined',str(c),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
print('Recorder supervisor command lifecycle, tickets, conflicts, leases and cleanup passed (ASan/UBSan).')
