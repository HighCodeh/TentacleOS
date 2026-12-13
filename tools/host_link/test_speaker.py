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

"""Validate shared melody catalog and production Companion speaker lifecycle."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
MEDIA=ROOT/"firmware_p4/components/Service/media_player"
with tempfile.TemporaryDirectory(prefix="highboy-speaker-") as directory:
    p=Path(directory);(p/"freertos").mkdir()
    (p/"esp_log.h").write_text("#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (p/"esp_heap_caps.h").write_text("#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n")
    (p/"led_control.h").write_text("void led_signal_info(void);void led_signal_warning(void);void led_signal_error(void);\n")
    (p/"sys_prio.h").write_text("#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n")
    (p/"freertos/FreeRTOS.h").write_text("#define pdPASS 1\n")
    (p/"freertos/task.h").write_text("int xTaskCreatePinnedToCoreWithCaps(void(*)(void*),const char*,unsigned,void*,unsigned,void*,int,unsigned);void vTaskDeleteWithCaps(void*);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};\nenum {SPI_ID_AUDIO_SPEAKER_CATALOG=0xA20,SPI_ID_AUDIO_SPEAKER_START,SPI_ID_AUDIO_SPEAKER_STATUS,SPI_ID_AUDIO_SPEAKER_STOP};\n")
    (p/"host_link_player.h").write_text("#include <stdbool.h>\nbool host_player_is_active(void);\n")
    (p/"audio_i2s.h").write_text("#pragma once\n#include <stdbool.h>\n#include <stdint.h>\ntypedef int esp_err_t;\n#define ESP_OK 0\ntypedef struct {uint16_t freq_hz,dur_ms;} audio_note_t;\nint audio_i2s_play_song_cb(const audio_note_t*,int,float,bool(*)(int,int,uint16_t,void*),void*);const char *esp_err_to_name(int);\n")
    (p/"test.c").write_text(r"""
#include "host_link_speaker.h"
#include "speaker_catalog.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static bool task_fail,player;
static int infos,deleted,play_error;
static void (*task)(void*);
bool host_player_is_active(void){return player;}
int xTaskCreatePinnedToCoreWithCaps(void(*fn)(void*),const char*n,unsigned size,void*arg,unsigned priority,void*out,int core,unsigned caps){assert(size==8192&&caps==3&&core==0);if(task_fail)return 0;task=fn;return 1;}
void vTaskDeleteWithCaps(void *p){deleted++;}
void led_signal_info(void){infos++;}void led_signal_warning(void){}void led_signal_error(void){}
const char *esp_err_to_name(int e){return "fake";}
int audio_i2s_play_song_cb(const audio_note_t*n,int count,float amp,bool(*cb)(int,int,uint16_t,void*),void*c){assert(count>0&&count<=64&&amp==0.75f);if(play_error)return play_error;for(int i=0;i<count;i++){assert(n[i].dur_ms);if(!cb(i,count,n[i].freq_hz,c))break;}return 0;}
int main(void){
 assert(speaker_catalog_count()==3&&speaker_catalog_category(3)==0);unsigned songs=0;
 for(unsigned c=0;c<3;c++){const speaker_catalog_category_t *cat=speaker_catalog_category(c);assert(cat&&cat->name);songs+=cat->count;for(unsigned i=0;i<cat->count;i++)assert(cat->songs[i].count<=64&&cat->songs[i].count);}
 assert(songs==17);
 uint8_t out[512],request[2]={0,0};uint16_t len;uint32_t ticket;
 assert(host_speaker_handle(0xA20,request,1,out,512,&len)==0&&out[0]==3&&out[1]==6&&len==262);
 assert(!strcmp((char*)out+2,"Chiptunes")&&!strcmp((char*)out+34,"Mario"));
 assert(host_speaker_handle(0xA20,request,1,out,33,&len)==SPI_STATUS_INVALID_ARG);
 player=true;assert(host_speaker_handle(0xA21,request,2,out,4,&len)==SPI_STATUS_BUSY);player=false;
 task_fail=true;assert(host_speaker_handle(0xA21,request,2,out,4,&len)==SPI_STATUS_ERROR&&!host_speaker_is_active());task_fail=false;
 assert(host_speaker_handle(0xA21,request,2,out,4,&len)==0);memcpy(&ticket,out,4);
 assert(host_speaker_handle(0xA21,request,2,out,4,&len)==SPI_STATUS_BUSY);
 task(0);assert(deleted==1&&infos==1&&!host_speaker_is_active());out[12]=0xAA;
 assert(host_speaker_handle(0xA22,(void*)&ticket,4,out,12,&len)==0&&len==12&&out[12]==0xAA&&out[0]==0);
 uint16_t note,count;memcpy(&note,out+6,2);memcpy(&count,out+8,2);assert(note==count&&count==12);
 ticket++;assert(host_speaker_handle(0xA22,(void*)&ticket,4,out,12,&len)==SPI_STATUS_INVALID_ARG);
 assert(host_speaker_handle(0xA21,request,2,out,4,&len)==0);memcpy(&ticket,out,4);host_speaker_stop();task(0);
 assert(host_speaker_handle(0xA22,(void*)&ticket,4,out,12,&len)==0&&out[1]==1&&infos==1);
 request[1]=99;assert(host_speaker_handle(0xA21,request,2,out,4,&len)==SPI_STATUS_INVALID_ARG);
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),"-I",str(MEDIA/"include"),str(SRC/"host_link_speaker.c"),str(MEDIA/"speaker_catalog.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("Speaker catalog and worker: 17 melodies, bounds, player contention, task failure, cancellation and tickets passed.")
