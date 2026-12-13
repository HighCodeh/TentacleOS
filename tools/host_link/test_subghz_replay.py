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

"""Exercise actual saved replay admission and cleanup without RF hardware."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_subghz.c').read_text()
body=source.split('    case SPI_ID_SUBGHZ_REPLAY_CONTINUOUS: {',1)[1].split('    case SPI_ID_SUBGHZ_SPECTRUM_START:',1)[0].rsplit('}',1)[0]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <stdio.h>
#define SUBGHZ_NAME_MAX 48
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_ID_SUBGHZ_REPLAY_CONTINUOUS 0x0911
static void *s_rx_task,*s_spec_task;
static atomic_bool s_owns_replay, s_spec_run;
#define SUBGHZ_STATUS_BYTES 5
static int spectrum_error;
static int subghz_spectrum_get_error(void){return spectrum_error;}
typedef int esp_err_t;
typedef struct {bool is_busy;} subghz_tx_status_t;
typedef struct {struct{bool repeat_until_stopped;}config;} subghz_replay_t;
static int load_error,send_error,loads,sends,frees;
static bool busy,repeated;
static void subghz_tx_get_status(subghz_tx_status_t *s){s->is_busy=busy;}
static void ensure_storage(void){}
static int subghz_replay_load(const char*n,subghz_replay_t*r){assert(!strcmp(n,"test"));(void)r;loads++;return load_error;}
static int subghz_replay_send(const subghz_replay_t*r){sends++;repeated=r->config.repeat_until_stopped;return send_error;}
static void subghz_replay_free(subghz_replay_t*r){(void)r;frees++;}
static int replay(uint16_t cmd,const uint8_t*payload,uint16_t plen){
"""
tests=r"""
int main(void){
 uint8_t out[5]={0};uint16_t out_len=0;
 spectrum_error=0x107;s_spec_run=true;
 assert(spectrum_status(0,out,5,&out_len)==SPI_STATUS_OK);
 assert(out_len==5&&out[0]==1&&out[1]==7&&out[2]==1&&out[3]==0&&out[4]==0);
 assert(spectrum_status(1,out,5,&out_len)==SPI_STATUS_INVALID_ARG);
 assert(spectrum_status(0,out,4,&out_len)==SPI_STATUS_INVALID_ARG);
 spectrum_error=-1;s_spec_run=false;
 assert(spectrum_status(0,out,5,&out_len)==SPI_STATUS_OK&&out[0]==0&&out[4]==255);
 const uint8_t name[]="test";
 assert(replay(0x0911,name,4)==0);assert(repeated&&sends==1&&frees==1&&s_owns_replay);
 assert(replay(0x0905,name,4)==0);assert(!repeated&&sends==2&&frees==2);
 for(int i=0;i<3;i++){
  busy=i==0;s_rx_task=i==1?(void*)1:NULL;s_spec_task=i==2?(void*)1:NULL;
  assert(replay(0x0911,name,4)==SPI_STATUS_BUSY);assert(loads==2);
 }
 busy=false;s_rx_task=s_spec_task=NULL;
 assert(replay(0x0911,NULL,4)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,name,0)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,name,48)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,name,5)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,(const uint8_t*)"../x",4)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,(const uint8_t*)"te..st",6)==SPI_STATUS_INVALID_ARG);
 assert(replay(0x0911,(const uint8_t*)"a/b",3)==SPI_STATUS_INVALID_ARG);
 s_owns_replay=false;load_error=1;
 assert(replay(0x0911,name,4)==SPI_STATUS_ERROR);assert(frees==3&&sends==2&&!s_owns_replay);
 load_error=0;send_error=1;
 assert(replay(0x0911,name,4)==SPI_STATUS_ERROR);assert(frees==4&&sends==3&&!s_owns_replay);
 puts("Saved replay admission, continuous mode, ownership and cleanup passed");
}
"""
status_body=source.split('    case SPI_ID_SUBGHZ_SPECTRUM_STATUS: {',1)[1].split('    case SPI_ID_SUBGHZ_RX_START:',1)[0].rsplit('}',1)[0]
status_function='static int spectrum_status(uint16_t plen,uint8_t*out,uint16_t out_cap,uint16_t*out_len){'+status_body+'}\n'
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+body+'}\n'+status_function+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
