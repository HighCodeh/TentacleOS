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

"""Execute gauge electrical fallback and board NTC conversion with real drivers."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[3]
DRIVER=ROOT/'firmware_p4/components/Drivers/bq25896'
source=r"""
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "bq27220.c"
#include "battery_ntc.h"
static uint16_t registers[256];
static int fail_at=-1, removed, added, reads;
void *i2c_get_bus(void){return (void*)1;}
int i2c_master_bus_add_device(void *bus,const i2c_device_config_t *cfg,void **out){
 assert(bus && cfg->device_address==0x55 && cfg->scl_speed_hz==100000);
 *out=(void*)2;added++;return ESP_OK;
}
int i2c_master_bus_rm_device(void *dev){assert(dev==(void*)2);removed++;return ESP_OK;}
int i2c_master_transmit_receive(void *dev,const uint8_t *reg,size_t n,uint8_t *out,size_t size,int timeout){
 assert(dev==(void*)2 && n==1 && size==2 && timeout==100);reads++;
 if(*reg==fail_at)return ESP_FAIL;
 out[0]=registers[*reg]&255;out[1]=registers[*reg]>>8;return ESP_OK;
}
int main(void){
 registers[0x08]=3350;registers[0x0c]=(uint16_t)-267;registers[0x14]=(uint16_t)-250;
 registers[0x12]=3000;registers[0x3c]=3000;registers[0x2c]=6;registers[0x0a]=8;registers[0x3a]=0x20;
 bq27220_sample_t s={0};assert(bq27220_read_sample(&s)==ESP_OK);
 assert(s.voltage_mv==3350 && s.current_ma==-267 && s.average_current_ma==-250);
 assert(s.design_mah==3000 && s.soc_pct==6);
 registers[0x12]=0;registers[0x2c]=65535;
 memset(&s,0x55,sizeof(s));bq27220_sample_t before=s;
 assert(bq27220_read_sample(&s)==ESP_ERR_INVALID_RESPONSE && !memcmp(&s,&before,sizeof(s)));
 assert(bq27220_read_electrical(&s)==ESP_OK && s.voltage_mv==3350 && s.current_ma==-267);
 assert(s.full_mah==0 && s.soc_pct==0); // Caller must not publish this as calibrated capacity.
 const int invalid_status[]={0,0x420};
 for(unsigned i=0;i<sizeof(invalid_status)/sizeof(invalid_status[0]);i++){
  registers[0x3a]=invalid_status[i];assert(bq27220_read_electrical(&s)==ESP_ERR_INVALID_RESPONSE);
 }
 registers[0x3a]=0x20;registers[0x0a]=0;
 assert(bq27220_read_electrical(&s)==ESP_ERR_INVALID_RESPONSE);registers[0x0a]=8;
 const int electrical_regs[]={0x08,0x0c,0x14,0x28,0x0a,0x3a};
 for(unsigned i=0;i<sizeof(electrical_regs)/sizeof(electrical_regs[0]);i++){
  fail_at=electrical_regs[i];before=s;
  assert(bq27220_read_electrical(&s)==ESP_FAIL && !memcmp(&s,&before,sizeof(s)));
 }
 fail_at=-1;assert(bq27220_read_electrical(&s)==ESP_OK);
 assert(removed==added && reads>0);
 // Forward-divider calculation checks the inverse at temperatures across the operating range.
 for(int c=-10;c<=70;c++){
  double resistance=10000*exp(3380*(1.0/(c+273.15)-1.0/298.15));
  double parallel=27000*resistance/(27000+resistance);
  uint32_t ratio=(uint32_t)lround(100000*parallel/(4700+parallel));
  int16_t got=-123;assert(battery_ntc_estimate(ratio,&got));assert(abs(got-c*10)<=1);
 }
 int16_t t=123;assert(!battery_ntc_estimate(0,&t) && t==123);
 assert(!battery_ntc_estimate(100000,&t));assert(!battery_ntc_estimate(90000,&t));
 assert(!battery_ntc_estimate(60000,NULL));
 assert(battery_ntc_estimate(49365,&t) && t>=413 && t<=417);
 puts("PASS: independent electrical readings, invalid model/status, signed current, I2C failure cleanup; schematic NTC -10..70 C");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'esp_err.h').write_text('#pragma once\n#include <stddef.h>\ntypedef int esp_err_t;\nenum {ESP_OK,ESP_FAIL,ESP_ERR_INVALID_ARG,ESP_ERR_INVALID_STATE,ESP_ERR_INVALID_RESPONSE};\n')
 (p/'i2c_init.h').write_text('#pragma once\n#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include "esp_err.h"\ntypedef void *i2c_master_dev_handle_t;\ntypedef struct {int dev_addr_length,device_address,scl_speed_hz;} i2c_device_config_t;\n#define I2C_ADDR_BIT_LEN_7 7\nvoid *i2c_get_bus(void);\nint i2c_master_bus_add_device(void*,const i2c_device_config_t*,void**);\nint i2c_master_bus_rm_device(void*);\nint i2c_master_transmit_receive(void*,const uint8_t*,size_t,uint8_t*,size_t,int);\n')
 (p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined','-I'+str(p),'-I'+str(DRIVER),'-I'+str(DRIVER/'include'),str(p/'test.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True,timeout=30)
