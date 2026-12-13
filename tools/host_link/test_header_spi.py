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

"""Verify Companion SPI ownership, transfer bounds and partial-open cleanup."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_header_spi.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <string.h>
#include "host_link_header_spi.h"
#include "header_spi.h"
#include "spi_protocol.h"
static bool active;
static int opens,closes,transfers,error;
bool header_spi_is_active(void){return active;}
esp_err_t header_spi_open(const header_spi_config_t *config){assert(config->cs_pin==9&&config->control_pin==7);opens++;active=true;return error;}
esp_err_t header_spi_close(void){closes++;if(!error)active=false;return error;}
esp_err_t header_spi_transfer(const uint8_t *tx,uint8_t *rx,size_t length){assert(active);transfers++;memcpy(rx,tx,length);return error;}
esp_err_t header_spi_write(uint8_t pin,bool level){assert(pin==7&&level);return error;}
void led_signal_info(void){}
void led_signal_warning(void){}
int main(void){
 uint8_t config[7]={0x40,0x42,0x0f,0,9,7,0},out[128],tx[65]={1};uint16_t length;
 active=true;host_header_spi_stop();assert(closes==0);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_OPEN,config,7,out,128,&length)==SPI_STATUS_BUSY&&opens==0);
 active=false;error=ESP_ERR_INVALID_STATE;
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_OPEN,config,7,out,128,&length)==SPI_STATUS_BUSY&&host_header_spi_is_active());
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_OPEN,config,7,out,128,&length)==SPI_STATUS_BUSY&&opens==1);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_TRANSFER,tx,1,out,128,&length)==SPI_STATUS_BUSY&&transfers==0);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_STATUS,0,0,out,128,&length)==0&&out[1]==1);
 error=0;host_header_spi_stop();assert(!host_header_spi_is_active());
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_OPEN,config,7,out,128,&length)==0);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_OPEN,config,7,out,128,&length)==0&&opens==2);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_TRANSFER,tx,65,out,128,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_TRANSFER,tx,64,out,63,&length)==SPI_STATUS_INVALID_ARG&&transfers==0);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_TRANSFER,tx,64,out,64,&length)==0&&length==64&&out[0]==1);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_CONTROL,tx,1,out,128,&length)==0);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_STATUS,0,0,out,128,&length)==0&&length==9&&out[1]==3&&out[2]==9);
 error=ESP_ERR_INVALID_STATE;assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_CLOSE,0,0,out,1,&length)==0&&out[0]==1);
 assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_TRANSFER,tx,1,out,128,&length)==SPI_STATUS_BUSY);
 error=0;assert(host_header_spi_handle(SPI_ID_HOST_HEADER_SPI_CLOSE,0,0,out,1,&length)==0&&!out[0]);
 assert(!host_header_spi_is_active());
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n')
 (path/'led_control.h').write_text(notice+'void led_signal_info(void);\nvoid led_signal_warning(void);\n')
 names=['OPEN','TRANSFER','CONTROL','CLOSE','STATUS']
 constants=[('SPI_ID_HOST_HEADER_SPI_'+name,0x6b+index) for index,name in enumerate(names)]+[('SPI_STATUS_OK',0),('SPI_STATUS_INVALID_ARG',1),('SPI_STATUS_BUSY',2),('SPI_STATUS_ERROR',3),('SPI_STATUS_UNSUPPORTED',4)]
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in constants))
 (path/'test.c').write_text(notice+fixture)
 includes=[path,root/'firmware_p4/components/Service/host_link/include',root/'firmware_p4/components/Drivers/header_spi/include']
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Companion SPI ownership, partial open, bounded transfers and cleanup retry passed')
