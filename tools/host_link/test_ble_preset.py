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

"""Exercise the production BLE master preset adapter with storage-service doubles."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
service=root/'firmware_p4/components/Service'
source=service/'host_link/host_link_ble_preset.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <string.h>
#include "connection_settings.h"
#include "host_link_ble_preset.h"
#include "spi_protocol.h"
static tos_config_ble_t config={.enabled=true,.name="Original",.max_conn=1,.advertising=true},submitted;
static connection_settings_status_t status;
static int requests,error;
void led_signal_warning(void){}
void connection_settings_get_config(tos_config_wifi_t *wifi,tos_config_ble_t *ble){(void)wifi;*ble=config;}
void connection_settings_get_status(connection_settings_status_t *out){*out=status;}
esp_err_t connection_settings_validate_ble(const tos_config_ble_t *value){return value->max_conn?ESP_OK:1;}
esp_err_t connection_settings_store_ble(const tos_config_ble_t *value){requests++;if(!error){submitted=*value;status.is_busy=true;status.has_result=false;status.kind=CONNECTION_SETTINGS_BLE;}return error;}
int main(void){
 uint8_t out[64],payload[]={4,1,0,'N','e','x','t'};
 host_rf_request_t request={.command=SPI_ID_HOST_BLE_PRESET_GET,.out=out,.capacity=sizeof(out)};
 assert(host_ble_preset_handle(&request)==SPI_STATUS_OK&&request.out_length==38);
 assert(out[1]==8&&out[3]==1&&out[4]==1&&out[5]==CONNECTION_SETTINGS_NAME_MAX&&!memcmp(out+7,"Original",8));
 request.capacity=37;assert(host_ble_preset_handle(&request)==SPI_STATUS_INVALID_ARG&&request.out_length==0);request.capacity=sizeof(out);
 request.command=SPI_ID_HOST_BLE_PRESET_SAVE;request.payload=payload;request.length=sizeof(payload);
 assert(host_ble_preset_handle(&request)==SPI_STATUS_OK&&request.out_length==4);
 assert(submitted.enabled&&!submitted.advertising&&!strcmp(submitted.name,"Next"));
 uint8_t ticket[4];memcpy(ticket,out,4);
 assert(host_ble_preset_handle(&request)==SPI_STATUS_BUSY&&requests==1);
 request.command=SPI_ID_HOST_BLE_PRESET_STATUS;request.payload=ticket;request.length=4;
 assert(host_ble_preset_handle(&request)==SPI_STATUS_OK&&out[0]==1);
 status.is_busy=false;status.has_result=true;status.error=-1;status.revision++;
 assert(host_ble_preset_handle(&request)==SPI_STATUS_OK&&out[0]==0&&out[1]==0);int result;memcpy(&result,out+2,4);assert(result==-1);
 status.error=0;assert(host_ble_preset_handle(&request)==SPI_STATUS_OK);memcpy(&result,out+2,4);assert(result==0);
 status.revision++;assert(host_ble_preset_handle(&request)==SPI_STATUS_NOT_FOUND);
 request.command=SPI_ID_HOST_BLE_PRESET_SAVE;request.payload=payload;request.length=sizeof(payload);
 payload[2]=2;assert(host_ble_preset_handle(&request)==SPI_STATUS_INVALID_ARG);payload[2]=0;
 payload[3]=0;assert(host_ble_preset_handle(&request)==SPI_STATUS_INVALID_ARG);payload[3]='N';
 request.length--;assert(host_ble_preset_handle(&request)==SPI_STATUS_INVALID_ARG);request.length++;
 error=ESP_ERR_INVALID_STATE;assert(host_ble_preset_handle(&request)==SPI_STATUS_BUSY);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGW(tag,...) ((void)(tag))\n')
 (path/'led_control.h').write_text(notice+'void led_signal_warning(void);\n')
 (path/'tos_flash_paths.h').write_text(notice+'#pragma once\n')
 constants=[('SPI_ID_HOST_BLE_PRESET_'+name,value) for name,value in [('GET',0x7d),('SAVE',0x7e),('STATUS',0x80)]]+[('SPI_STATUS_'+name,i) for i,name in enumerate(['OK','INVALID_ARG','BUSY','ERROR','UNSUPPORTED','NOT_FOUND'])]
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in constants))
 (path/'test.c').write_text(notice+fixture)
 includes=[path,service/'host_link/include',root/'common/metadata',service/'connection_settings/include',service/'storage_api/include',root/'firmware_p4/components/Drivers/st25r3916/include']
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('BLE master preset validation, preserved radio state and ticket lifecycle passed')
