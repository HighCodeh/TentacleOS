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

"""Verify production Companion GPIO bounds, ownership and cleanup retry."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_gpio.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include <string.h>
#include "host_link_gpio.h"
#include "gpio_header.h"
#include "spi_protocol.h"
static int opens,closes,writes,reads,error;
static const gpio_hdr_info_t info={.pin=13,.gpio=12,.klass=GPIO_HDR_FREE,.label="GPIO12",.func="External GPIO",.owner="GPS diagnostic"};
esp_err_t gpio_header_begin(void){opens++;return error;}
esp_err_t gpio_header_restore_all(void){closes++;return error;}
const gpio_hdr_info_t *gpio_header_info(int index){(void)index;return &info;}
bool gpio_header_is_actionable(int index){return index==12;}
gpio_hdr_mode_t gpio_header_mode(int index){(void)index;return GPIO_HDR_MODE_OUTPUT;}
bool gpio_header_level(int index){(void)index;return true;}
int gpio_header_read(int index){(void)index;reads++;return -1;}
uint8_t gpio_header_pwm_get(int index){(void)index;return 25;}
esp_err_t gpio_header_set_mode(int index,gpio_hdr_mode_t mode){assert(index==12&&mode<=3);writes++;return error;}
esp_err_t gpio_header_write(int index,bool value){assert(index==12&&value);writes++;return error;}
esp_err_t gpio_header_pwm_duty(int index,uint8_t duty){assert(index==12&&duty<=100);writes++;return error;}
void led_signal_info(void){}
void led_signal_warning(void){}
int main(void){
 uint8_t in[3]={13,0,1},out[128];uint16_t length;
 host_gpio_stop();assert(closes==0);
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_INFO,in,1,out,97,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_INFO,in,1,out,sizeof(out),&length)==0&&length==98);
 assert(out[5]==255&&out[7]==255&&!out[9]&&reads==0&&opens==0);
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_SET,in,3,out,sizeof(out),&length)==SPI_STATUS_BUSY);
 error=ESP_ERR_INVALID_STATE;assert(host_gpio_handle(SPI_ID_HOST_GPIO_OPEN,0,0,out,sizeof(out),&length)==SPI_STATUS_BUSY&&!host_gpio_is_active());
 error=0;assert(host_gpio_handle(SPI_ID_HOST_GPIO_OPEN,0,0,out,sizeof(out),&length)==0&&host_gpio_is_active());
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_OPEN,0,0,out,sizeof(out),&length)==0&&opens==2);
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_INFO,in,1,out,sizeof(out),&length)==0&&out[5]==1&&out[6]==1&&out[7]==255&&out[8]==25&&out[9]==1);
 for(int i=16;i<26;i++)assert(out[i]==0);
 for(int action=0;action<3;action++){in[1]=action;assert(host_gpio_handle(SPI_ID_HOST_GPIO_SET,in,3,out,sizeof(out),&length)==0);}
 assert(writes==3);in[0]=14;assert(host_gpio_handle(SPI_ID_HOST_GPIO_SET,in,3,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);in[0]=13;in[2]=101;assert(host_gpio_handle(SPI_ID_HOST_GPIO_SET,in,3,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_gpio_handle(SPI_ID_HOST_GPIO_CLOSE,0,0,out,0,&length)==SPI_STATUS_INVALID_ARG&&closes==0);
 error=ESP_ERR_INVALID_STATE;assert(host_gpio_handle(SPI_ID_HOST_GPIO_CLOSE,0,0,out,1,&length)==0&&out[0]==1&&host_gpio_is_active());
 error=0;host_gpio_stop();assert(!host_gpio_is_active()&&closes==2);host_gpio_stop();assert(closes==2);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n')
 (path/'esp_log.h').write_text(notice+'#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n')
 (path/'led_control.h').write_text(notice+'void led_signal_info(void);\nvoid led_signal_warning(void);\n')
 (path/'spi_protocol.h').write_text(notice+'\n'.join('#define '+name+' '+str(value) for name,value in [('SPI_ID_HOST_GPIO_INFO',0x67),('SPI_ID_HOST_GPIO_OPEN',0x68),('SPI_ID_HOST_GPIO_SET',0x69),('SPI_ID_HOST_GPIO_CLOSE',0x6a),('SPI_STATUS_OK',0),('SPI_STATUS_INVALID_ARG',1),('SPI_STATUS_BUSY',2),('SPI_STATUS_ERROR',3),('SPI_STATUS_UNSUPPORTED',4)]))
 (path/'test.c').write_text(notice+fixture)
 includes=[path,root/'firmware_p4/components/Service/host_link/include',root/'firmware_p4/components/Drivers/gpio_header/include']
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',*[f'-I{p}' for p in includes],str(source),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('GPIO remote bounds, passive metadata, owned mutations and cleanup retry passed')
