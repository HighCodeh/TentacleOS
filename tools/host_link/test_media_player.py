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

"""Validate actual media parsers and owner-gated controls with malformed files."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/media_player/media_player.c').read_text()
def function(signature):
 start=source.index(signature)
 return source[start:source.index('\n}',start)+2]
constants='\n'.join(line for line in source.splitlines() if line.startswith('#define PLAYER_'))
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_SIZE 2
#define ESP_ERR_NOT_SUPPORTED 3
#define ESP_ERR_INVALID_STATE 4
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
static int s_lock;
static const void *s_owner;
static atomic_bool s_stop,s_pause,s_seek_pending;
static uint32_t s_seek_ms;
static bool s_is_wav;
static struct {bool active;uint32_t sample_rate,duration_ms;} s_status;
typedef struct {uint32_t rate,size;uint16_t channels;long offset;}media_player_wav_t;
static void u32(uint8_t *p,uint32_t v){for(int i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static FILE *wave(uint8_t *bytes,size_t size){FILE *f=tmpfile();assert(f);assert(fwrite(bytes,1,size,f)==size);rewind(f);return f;}
"""
test=r"""
int main(void){
 uint8_t bytes[48]={0};memcpy(bytes,"RIFF",4);u32(bytes+4,40);memcpy(bytes+8,"WAVEfmt ",8);u32(bytes+16,16);bytes[20]=1;bytes[22]=1;u32(bytes+24,44100);u32(bytes+28,88200);bytes[32]=2;bytes[34]=16;memcpy(bytes+36,"data",4);u32(bytes+40,4);
 media_player_wav_t info;FILE *f=wave(bytes,sizeof(bytes));assert(parse_wav(f,&info)==0);assert(info.rate==44100&&info.channels==1&&info.size==4&&info.offset==44);fclose(f);
 for(size_t n=0;n<sizeof(bytes);n++){f=wave(bytes,n);assert(parse_wav(f,&info)!=0);fclose(f);}
 bytes[20]=3;f=wave(bytes,sizeof(bytes));assert(parse_wav(f,&info)==ESP_ERR_NOT_SUPPORTED);fclose(f);bytes[20]=1;
 bytes[34]=24;f=wave(bytes,sizeof(bytes));assert(parse_wav(f,&info)==ESP_ERR_NOT_SUPPORTED);fclose(f);bytes[34]=16;
 u32(bytes+16,0xffffffffU);f=wave(bytes,sizeof(bytes));assert(parse_wav(f,&info)==ESP_ERR_INVALID_SIZE);fclose(f);
 uint8_t id3[14]={'I','D','3',4,0,0,0,0,0,4};f=wave(id3,sizeof(id3));assert(skip_id3(f)==0&&ftell(f)==14);fclose(f);
 id3[9]=127;f=wave(id3,sizeof(id3));assert(skip_id3(f)==ESP_ERR_INVALID_SIZE);fclose(f);
 id3[9]=128;f=wave(id3,sizeof(id3));assert(skip_id3(f)==ESP_ERR_INVALID_ARG);fclose(f);
 uint8_t raw[4]={0xff,0xfb,0x90,0};f=wave(raw,sizeof(raw));assert(skip_id3(f)==0&&ftell(f)==0);fclose(f);
 int owner=0,other=0;s_owner=&owner;media_player_stop(&other);assert(!s_stop);media_player_pause(&other,true);assert(!s_pause);media_player_pause(&owner,true);assert(s_pause);media_player_stop(&owner);assert(s_stop);
 s_stop=false;s_status.active=true;s_status.sample_rate=8000;s_status.duration_ms=2000;s_is_wav=true;
 assert(media_player_seek(&other,1000)==ESP_ERR_INVALID_STATE);assert(!s_seek_pending);
 assert(media_player_seek(&owner,1000)==ESP_OK);assert(s_seek_pending);
 media_player_wav_t w={.rate=8000,.channels=2,.size=64000,.offset=44};uint32_t consumed=0;
 f=tmpfile();assert(f);assert(seek_wav(f,&w,&consumed)==ESP_OK);assert(consumed==32000&&ftell(f)==32044&&!s_seek_pending);
 assert(media_player_seek(&owner,UINT32_MAX)==ESP_OK);assert(seek_wav(f,&w,&consumed)==ESP_OK);assert(consumed==64000);
 assert(media_player_seek(&owner,0)==ESP_OK);assert(seek_wav(f,&w,&consumed)==ESP_OK);assert(consumed==0&&ftell(f)==44);
 s_pause=true;assert(media_player_seek(&owner,500)==ESP_OK);assert(seek_wav(f,&w,&consumed)==ESP_OK);assert(consumed==16000&&s_pause);fclose(f);
 s_is_wav=false;assert(media_player_seek(&owner,500)==ESP_ERR_NOT_SUPPORTED);s_is_wav=true;s_status.sample_rate=0;assert(media_player_seek(&owner,500)==ESP_ERR_NOT_SUPPORTED);
 s_stop=true;assert(media_player_seek(&owner,500)==ESP_ERR_INVALID_STATE);
 puts("Media WAV/ID3 bounds and owner-gated controls passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);body=fixture+constants+'\n'+''.join(function(sig) for sig in ['static uint32_t read_u32(', 'static uint16_t read_u16(', 'static esp_err_t parse_wav(', 'static esp_err_t skip_id3(', 'void media_player_stop(', 'void media_player_pause(', 'esp_err_t media_player_seek(', 'static esp_err_t seek_wav('])+test
 (p/'test.c').write_text(body)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
