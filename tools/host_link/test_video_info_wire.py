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

"""Test the production Player metadata wire adapter with controlled service replies."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/"firmware_p4/components/Service"
with tempfile.TemporaryDirectory(prefix="highboy-video-wire-") as directory:
    temp=Path(directory)
    (temp/"esp_log.h").write_text('#define ESP_LOGW(tag,...) ((void)(tag))\n')
    (temp/"led_control.h").write_text('static inline void led_signal_warning(void){}\n')
    (temp/"spi_protocol.h").write_text("""
enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_BUSY,SPI_STATUS_ERROR,SPI_STATUS_UNSUPPORTED};
enum {SPI_ID_AUDIO_PLAYER_START=16,SPI_ID_AUDIO_PLAYER_STOP,SPI_ID_AUDIO_PLAYER_PAUSE,SPI_ID_AUDIO_PLAYER_STATUS,SPI_ID_AUDIO_PLAYER_SEEK,SPI_ID_AUDIO_VIDEO_INFO,SPI_ID_AUDIO_VIDEO_COVER};
""")
    (temp/"media_player.h").write_text("""
#include <stdint.h>
#include <stdbool.h>
#define MEDIA_PLAYER_PATH_MAX 256
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NOT_SUPPORTED 2
typedef int esp_err_t;
typedef struct {bool active,paused;uint32_t position_ms,duration_ms,sample_rate,error;} media_player_status_t;
static inline const char *esp_err_to_name(int e){return "test";}
static inline bool media_player_is_owned_by(const void *p){return false;}
static inline void media_player_stop(const void *p){}
static inline void media_player_pause(const void *p,bool v){}
static inline int media_player_start(const char *p,const void *o){return 0;}
static inline int media_player_seek(const void *p,uint32_t v){return 0;}
static inline void media_player_status(media_player_status_t *p){}
""")
    (temp/"test.c").write_text(r"""
#include "host_link_player.h"
#include "mp4_meta.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static int calls;
static const char *expected_path="/sdcard/video.MP4";
static bool success=true;
static long cover_offset=1234;
static uint32_t cover_size=456;
bool mp4_meta_parse(const char *path,mp4_meta_t *out){
 calls++;assert(strcmp(path,expected_path)==0);
 memset(out,0,sizeof(*out));strcpy(out->title,"Title");
 out->cover_fmt=MP4_COVER_PNG;out->cover_off=cover_offset;out->cover_size=cover_size;
 out->width=1920;out->height=1080;out->duration_sec=125;out->vcodec=MP4_VCODEC_H264;out->has_audio=true;
 return success;
}
int main(void){
 uint8_t out[211];uint16_t length;memset(out,0xAA,sizeof(out));
 const char *valid="/sdcard/video.MP4";
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)valid,strlen(valid),out,210,&length)==SPI_STATUS_OK);
 assert(length==210&&out[210]==0xAA&&strcmp((char*)out,"Title")==0);
 assert(out[200]==125&&out[204]==0x80&&out[205]==7&&out[206]==0x38&&out[207]==4&&out[208]==1&&out[209]==1);
 const char *assets="/assets/video.MOV";expected_path=assets;
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)assets,strlen(assets),out,210,&length)==SPI_STATUS_OK);
 assert(length==210&&strcmp((char*)out,"Title")==0);
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_COVER,(const void*)assets,strlen(assets),out,9,&length)==SPI_STATUS_OK);
 assert(length==9&&out[0]==2);
 expected_path=valid;
 const char *bad[]={"/assets-other/video.mp4","/assets/../video.mp4","/assets/video.wav","/assets/video\\x.mp4","/sdcard-other/video.mp4","/sdcard/../video.mp4","/sdcard/video.wav","/sdcard/video\\x.mp4"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)bad[i],strlen(bad[i]),out,210,&length)==SPI_STATUS_INVALID_ARG);assert(length==0);
 }
 assert(calls==3);
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)valid,strlen(valid),out,209,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)valid,strlen(valid)+1,out,210,&length)==SPI_STATUS_INVALID_ARG);
 memset(out,0xAA,sizeof(out));
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_COVER,(const void*)valid,strlen(valid),out,9,&length)==SPI_STATUS_OK);
 assert(length==9&&out[9]==0xAA&&out[0]==2&&out[1]==0xd2&&out[2]==4&&out[5]==0xc8&&out[6]==1);
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_COVER,(const void*)valid,strlen(valid),out,8,&length)==SPI_STATUS_INVALID_ARG);
 cover_offset=-1;
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_COVER,(const void*)valid,strlen(valid),out,9,&length)==SPI_STATUS_OK);
 for(unsigned i=0;i<9;i++)assert(out[i]==0);
 cover_offset=0xfffffff0L;cover_size=32;
 assert(host_player_handle(SPI_ID_AUDIO_VIDEO_COVER,(const void*)valid,strlen(valid),out,9,&length)==SPI_STATUS_OK);
 for(unsigned i=0;i<9;i++)assert(out[i]==0);
 success=false;assert(host_player_handle(SPI_ID_AUDIO_VIDEO_INFO,(const void*)valid,strlen(valid),out,210,&length)==SPI_STATUS_ERROR);assert(length==0);
 return 0;
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(temp),
        "-I",str(SOURCE/"host_link/include"),"-I",str(SOURCE/"media_player/include"),
        str(SOURCE/"host_link/host_link_player.c"),str(temp/"test.c"),"-o",str(temp/"test")],check=True)
    subprocess.run([str(temp/"test")],check=True,timeout=10)
print("Player metadata wire: passed (ASan/UBSan).")
