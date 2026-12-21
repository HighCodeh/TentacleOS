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

"""Check hotspot preset wire validation, private credentials and persistence tickets."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
service=root/'firmware_p4/components/Service'
source=service/'host_link/host_link_hotspot.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <string.h>
#include "connection_settings.h"
#include "host_link_hotspot.h"
#include "spi_protocol.h"
static tos_config_wifi_t config={.enabled=true,.ap={.ssid="Original",.password="secret-pass",.ip_addr="192.168.4.1",.max_conn=4},.client={.ssid="Uplink",.password="uplink-secret"}},submitted;
static connection_settings_status_t status;
static int requests,error;
void led_signal_warning(void){}
void connection_settings_get_config(tos_config_wifi_t *wifi,tos_config_ble_t *ble){(void)ble;*wifi=config;}
void connection_settings_get_status(connection_settings_status_t *out){*out=status;}
esp_err_t connection_settings_store_wifi(const tos_config_wifi_t *wifi){requests++;if(!error){submitted=*wifi;status.is_busy=true;status.has_result=false;status.kind=CONNECTION_SETTINGS_WIFI;}return error;}
int main(void){
 uint8_t out[128],request[]={0,8,4,0,0,'N','e','x','t'};uint16_t length;
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_GET,0,0,out,128,&length)==0&&length==53&&out[3]==1);
 assert(memcmp(out+21,"Original",8)==0&&out[2]==4);for(int i=29;i<53;i++)assert(out[i]==0);
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_GET,0,0,out,52,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==0&&length==4);
 uint8_t ticket[4];memcpy(ticket,out,4);
 assert(!strcmp(submitted.ap.ssid,"Next")&&!strcmp(submitted.ap.password,"secret-pass")&&!strcmp(submitted.client.password,"uplink-secret"));
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_STATUS,ticket,4,out,128,&length)==0&&out[0]==1);
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==SPI_STATUS_BUSY&&requests==1);
 status.is_busy=false;status.has_result=true;status.revision++;status.error=-1;
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_STATUS,ticket,4,out,128,&length)==0&&!out[0]&&!out[1]);int result;memcpy(&result,out+2,4);assert(result==-1);
 status.revision++;assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_STATUS,ticket,4,out,128,&length)==SPI_STATUS_NOT_FOUND);
 request[0]=2;assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==0&&!submitted.ap.password[0]);status.is_busy=false;
 request[0]=1;assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==SPI_STATUS_INVALID_ARG);
 request[0]=0;request[1]=9;assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==SPI_STATUS_INVALID_ARG);
 request[1]=8;request[5]=0;assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,request,sizeof(request),out,128,&length)==SPI_STATUS_INVALID_ARG);
 uint8_t replacement[]={1,4,1,8,7,'A','1','2','3','4','5','6','7','8','1','.','2','.','3','.','4'};
 assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,replacement,sizeof(replacement),out,128,&length)==0&&!strcmp(submitted.ap.password,"12345678")&&!strcmp(submitted.ap.ip_addr,"1.2.3.4"));
 status.is_busy=false;replacement[14]='x';assert(host_hotspot_handle(SPI_ID_HOST_HOTSPOT_SAVE,replacement,sizeof(replacement),out,128,&length)==SPI_STATUS_INVALID_ARG);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGW(tag,...) ((void)(tag))\n')
 (path/'led_control.h').write_text(notice+'void led_signal_warning(void);\n')
 (path/'tos_flash_paths.h').write_text(notice+'#pragma once\n')
 constants=[('SPI_ID_HOST_HOTSPOT_'+name,0x77+i) for i,name in enumerate(['GET','SAVE','STATUS'])]+[('SPI_STATUS_'+name,i) for i,name in enumerate(['OK','INVALID_ARG','BUSY','ERROR','UNSUPPORTED','NOT_FOUND'])]
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in constants))
 (path/'test.c').write_text(notice+fixture)
 includes=[path,service/'host_link/include',root/'common/metadata',service/'connection_settings/include',service/'storage_api/include']
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Hotspot preset privacy, validation, deferred requests and status tickets passed')
