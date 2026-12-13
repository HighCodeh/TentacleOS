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

"""Check production Sub-GHz configuration framing without accessing hardware."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_subghz.c').read_text()
a=source.index('static uint8_t handle_config(');b=source.index('\nstatic void ensure_storage',a)
rx=source.split('case SPI_ID_SUBGHZ_RX_START: {',1)[1].split('      atomic_store(&s_owns_capture',1)[0]
constants='\n'.join(line for line in source.splitlines() if line.startswith('#define SUBGHZ_CONFIG_'))
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define CC1101_CONFIG_COUNT 5
#define CC1101_RF_PATH_NONE 0
typedef struct {int preset;unsigned step;} cc1101_radio_config_t;
typedef struct {int preset;uint32_t freq;cc1101_radio_config_t radio;bool has_custom_radio;int16_t raw_rssi_threshold_dbm;}subghz_settings_t;
static subghz_settings_t current={.preset=1,.freq=433920000,.radio={1,0},.raw_rssi_threshold_dbm=-90};
static void *s_rx_task,*s_spec_task;
static unsigned mutations;
typedef int subghz_mode_t;
#define SUBGHZ_MODE_RAW 1
static int start_error,record_error,stops,configured,raw,legacy,records;
static int subghz_receiver_start_raw(const cc1101_radio_config_t *radio,uint32_t frequency,int16_t threshold){assert(radio->preset==current.preset&&frequency==current.freq&&threshold==current.raw_rssi_threshold_dbm);raw++;return start_error;}
static int subghz_receiver_raw_record(void){records++;return record_error;}
static void subghz_receiver_stop(void){stops++;}
static int subghz_receiver_start_configured(int mode,const cc1101_radio_config_t *radio,uint32_t frequency){assert(mode!=1&&radio->preset==current.preset&&frequency==current.freq);configured++;return start_error;}
static int subghz_receiver_start(int mode,int preset,uint32_t frequency){assert(mode==0&&preset==2&&frequency==315000000);legacy++;return start_error;}

static subghz_settings_t subghz_settings_get(void){return current;}
static int cc1101_rf_path_for_frequency(uint32_t frequency){return frequency==315000000||frequency==433920000;}
static void subghz_settings_set_freq(uint32_t frequency){mutations++;current.freq=frequency;}
static uint32_t read_sequence(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static int cc1101_config_from_preset(int preset,cc1101_radio_config_t *out){if(preset<1||preset>6)return ESP_ERR_INVALID_ARG;*out=(cc1101_radio_config_t){preset,0};return 0;}
static int subghz_settings_set_radio(const cc1101_radio_config_t *radio){mutations++;current.radio=*radio;current.preset=radio->preset;current.has_custom_radio=radio->step!=0;return 0;}
static int cc1101_config_step(cc1101_radio_config_t *radio,int field,int direction){assert(field<5&&(direction==1||direction==-1));radio->step++;return 0;}
static int subghz_settings_set_raw_rssi_threshold(int16_t threshold){if(threshold!=-127&&(threshold< -120||threshold> -20))return 1;mutations++;current.raw_rssi_threshold_dbm=threshold;return 0;}
static bool cc1101_config_is_fsk(const cc1101_radio_config_t *radio){return radio->preset==3;}
static uint32_t cc1101_config_value(const cc1101_radio_config_t *radio,int field){return radio->step+field;}
"""
test=r"""
int main(void){
 uint8_t out[64],data[8]={0};uint16_t size=0;
 assert(handle_config(false,NULL,0,out,64,&size)==0&&size==30&&out[0]==1&&out[1]==1&&out[3]==5);
 assert(read_sequence(out+4)==433920000&&read_sequence(out+10)==0);
 for(unsigned capacity=0;capacity<30;capacity++)assert(handle_config(true,data,5,out,capacity,&size)==SPI_STATUS_INVALID_ARG);
 assert(mutations==0);
 assert(handle_config(true,NULL,0,out,64,&size)==SPI_STATUS_INVALID_ARG);
 assert(handle_config(false,data,1,out,64,&size)==SPI_STATUS_INVALID_ARG);
 data[0]=0;assert(handle_config(true,data,5,out,64,&size)==0&&current.freq==0);
 data[1]=1;unsigned before=mutations;assert(handle_config(true,data,5,out,64,&size)==SPI_STATUS_INVALID_ARG&&mutations==before);
 data[0]=1;data[1]=3;assert(handle_config(true,data,2,out,64,&size)==0&&out[1]==3&&out[2]==2);
 data[1]=7;before=mutations;assert(handle_config(true,data,2,out,64,&size)==SPI_STATUS_INVALID_ARG&&mutations==before);
 data[0]=2;data[1]=4;data[2]=1;assert(handle_config(true,data,3,out,64,&size)==0&&out[2]==3);
 data[1]=5;before=mutations;assert(handle_config(true,data,3,out,64,&size)==SPI_STATUS_INVALID_ARG&&mutations==before);
 data[0]=3;assert(handle_config(true,data,1,out,64,&size)==0&&out[2]==2);
 data[0]=4;data[1]=(uint8_t)-127;data[2]=255;assert(handle_config(true,data,3,out,64,&size)==0&&current.raw_rssi_threshold_dbm==-127);
 data[1]=0;data[2]=0;before=mutations;assert(handle_config(true,data,3,out,64,&size)==SPI_STATUS_INVALID_ARG&&mutations==before);
 s_rx_task=out;assert(handle_config(true,data,3,out,64,&size)==SPI_STATUS_BUSY);assert(handle_config(false,NULL,0,out,64,&size)==0);s_rx_task=NULL;
 s_spec_task=out;assert(handle_config(true,data,3,out,64,&size)==SPI_STATUS_BUSY);
 s_spec_task=NULL;uint8_t request[6]={0,2,0xc0,0x84,0xc6,0x12};
 assert(start_request(request,6)==SPI_STATUS_OK&&legacy==1);
 assert(start_request(request,1)==SPI_STATUS_OK&&configured==1);
 request[0]=1;assert(start_request(request,1)==SPI_STATUS_OK&&raw==1&&records==1);
 record_error=77;assert(start_request(request,1)==SPI_STATUS_ERROR&&stops==1);
 start_error=77;assert(start_request(request,1)==SPI_STATUS_ERROR&&records==2&&stops==1);
 assert(start_request(NULL,1)==SPI_STATUS_INVALID_ARG);
 assert(start_request(request,2)==SPI_STATUS_INVALID_ARG);
 s_rx_task=out;assert(start_request(request,1)==SPI_STATUS_BUSY);
 puts("Sub-GHz configuration bounds, shared settings, modem steps and busy gating passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(source[:source.index('#include')]+fixture+constants+'\n'+source[a:b]+'\nstatic uint8_t start_request(const uint8_t *payload,uint16_t plen){'+rx+'return SPI_STATUS_OK;}\n'+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
