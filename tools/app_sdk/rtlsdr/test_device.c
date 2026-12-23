// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.


#include "rtl_device.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned calls,fail_at;
static uint8_t pointer,registers[256];
static int transfer(void *context,uint8_t type,uint16_t value,uint16_t index,uint8_t *data,uint16_t length) {
  (void)context;++calls;
  if(fail_at && calls==fail_at)return -123;
  if(type==0x40 && index==0x610 && value==0xc6){pointer=data[0];if(length==2)registers[pointer]=data[1];}
  if(type==0xc0){memset(data,0,length);if(index==0x600 && value==0xc6)data[0]=registers[pointer];}
  return length;
}
static void reset(void){calls=0;pointer=0;memset(registers,0,sizeof(registers));registers[0]=0xa3;registers[0x0e]=0x20;}
int main(void) {
 rtl_device_t device={.control=transfer};reset();assert(rtl_device_initialize(&device)==0);unsigned total=calls;
 for(fail_at=1;fail_at<=total;++fail_at){reset();assert(rtl_device_initialize(&device)==-123);assert(calls==fail_at);}
 fail_at=0;reset();registers[0]=0;assert(rtl_device_initialize(&device)==RTL_DEVICE_UNSUPPORTED);
 puts("PASS: FC0013 init, unsupported tuner and failure at every control request stops subsequent transfers");
}
