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
#include "protocol/tuner_fc0013.h"
#include "protocol/rtlsdr_i2c.h"
/* RTL2832U register sequence adapted from librtlsdr v2.0.3 (GPL-2.0-or-later),
 * Copyright 2012 Steve Markgraf and 2012 Dimitri Stolnikov. See README. */
#define RTL_CTRL_IN 0xc0U
#define RTL_CTRL_OUT 0x40U
#define RTL_BLOCK_USB 1U
#define RTL_BLOCK_SYSTEM 2U
#define RTL_BLOCK_I2C 6U
#define RTL_WRITE 0x10U
#define RTL_USB_SYSCTL 0x2000U
#define RTL_USB_ENDPOINT_CONTROL 0x2148U
#define RTL_USB_MAX_PACKET 0x2158U
#define RTL_DEMOD_CONTROL 0x3000U
#define RTL_DEMOD_CONTROL_1 0x300bU
#define RTL_GPIO_OUTPUT 0x3001U
#define RTL_GPIO_ENABLE 0x3003U
#define RTL_GPIO_DIRECTION 0x3004U
#define RTL_GAIN_TENTHS_DB 197
#define RTL_TUNER_BANDWIDTH_HZ 6000000U
static int transfer(rtl_device_t *d,uint8_t type,uint16_t value,uint16_t index,uint8_t *data,uint16_t size) {
  if(d->error)return d->error;
  int result=d->control(d->context,type,value,index,data,size);
  if(result!=(int)size)d->error=result<0?result:-1;
  return d->error?d->error:result;
}
static void write_reg(rtl_device_t *d,uint8_t block,uint16_t addr,uint16_t value,uint8_t size) {
  uint8_t data[2]={(uint8_t)(size==1?value:value>>8),(uint8_t)value};
  transfer(d,RTL_CTRL_OUT,addr,(block<<8)|RTL_WRITE,data,size);
}
static uint8_t read_reg(rtl_device_t *d,uint8_t block,uint16_t addr) {
  uint8_t value=0;transfer(d,RTL_CTRL_IN,addr,block<<8,&value,1);return value;
}
static void demod(rtl_device_t *d,uint8_t page,uint8_t addr,uint16_t value,uint8_t size) {
  uint8_t data[2]={(uint8_t)(size==1?value:value>>8),(uint8_t)value};
  transfer(d,RTL_CTRL_OUT,((uint16_t)addr<<8)|0x20,page|RTL_WRITE,data,size);
  transfer(d,RTL_CTRL_IN,0x0120,0x0a,data,1);
}
uint32_t rtlsdr_get_tuner_clock(void *unused) {(void)unused;return RTL_DEVICE_XTAL_HZ;}
int rtlsdr_i2c_write_fn(void *dev,uint8_t addr,uint8_t *data,int size) {
  return transfer(dev,RTL_CTRL_OUT,addr,(RTL_BLOCK_I2C<<8)|RTL_WRITE,data,(uint16_t)size);
}
int rtlsdr_i2c_read_fn(void *dev,uint8_t addr,uint8_t *data,int size) {
  return transfer(dev,RTL_CTRL_IN,addr,RTL_BLOCK_I2C<<8,data,(uint16_t)size);
}
int rtl_device_initialize(rtl_device_t *d) {
  if(!d || !d->control)return -1;
  d->error=0;d->stage="RTL2832U baseband";
  write_reg(d,RTL_BLOCK_USB,RTL_USB_SYSCTL,0x09,1);
  write_reg(d,RTL_BLOCK_USB,RTL_USB_MAX_PACKET,0x0002,2);
  write_reg(d,RTL_BLOCK_USB,RTL_USB_ENDPOINT_CONTROL,0x1002,2);
  write_reg(d,RTL_BLOCK_SYSTEM,RTL_DEMOD_CONTROL_1,0x22,1);
  write_reg(d,RTL_BLOCK_SYSTEM,RTL_DEMOD_CONTROL,0xe8,1);
  demod(d,1,1,0x14,1);demod(d,1,1,0x10,1);
  demod(d,1,0x15,0,1);demod(d,1,0x16,0,2);
  for(uint8_t i=0;i<6;++i)demod(d,1,0x16+i,0,1);
  static const int16_t fir[]={-54,-36,-41,-40,-32,-14,14,53,101,156,215,273,327,372,404,421};
  uint8_t packed[20];
  for(uint8_t i=0;i<8;++i)packed[i]=(uint8_t)fir[i];
  for(uint8_t i=0;i<8;i+=2){
    packed[8+i*3/2]=(uint8_t)(fir[8+i]>>4);
    packed[9+i*3/2]=(uint8_t)((fir[8+i]<<4)|((fir[9+i]>>8)&15));
    packed[10+i*3/2]=(uint8_t)fir[9+i];
  }
  for(uint8_t i=0;i<20;++i)demod(d,1,0x1c+i,packed[i],1);
  static const uint8_t regs[][3]={{0,0x19,5},{1,0x93,0xf0},{1,0x94,0x0f},{1,0x11,0},
    {1,4,0},{0,0x61,0x60},{0,6,0x80},{1,0xb1,0x1b},{0,0x0d,0x83}};
  for(uint32_t i=0;i<sizeof(regs)/sizeof(regs[0]);++i)demod(d,regs[i][0],regs[i][1],regs[i][2],1);
  if(d->error)return d->error;
  d->stage="FC0013 identification";
  demod(d,1,1,0x18,1);
  uint8_t chip=FC0013_CHECK_ADDR;
  rtlsdr_i2c_write_fn(d,FC0013_I2C_ADDR,&chip,1);
  rtlsdr_i2c_read_fn(d,FC0013_I2C_ADDR,&chip,1);
  if(d->error)return d->error;
  if(chip!=FC0013_CHECK_VAL){d->error=RTL_DEVICE_UNSUPPORTED;return d->error;}
  d->stage="FC0013 initialization";
  if(fc0013_init(d)<0)goto fail;
  d->stage="FC0013 tuning 433.92";
  if(fc0013_set_params(d,RTL_DEVICE_CENTER_HZ,RTL_TUNER_BANDWIDTH_HZ)<0)goto fail;
  if(fc0013_set_gain_mode(d,1)<0 || fc0013_set_lna_gain(d,RTL_GAIN_TENTHS_DB)<0)goto fail;
  demod(d,1,1,0x10,1);
  d->stage="RTL sample rate / Bias-T OFF";
  uint32_t ratio=(uint32_t)(((uint64_t)RTL_DEVICE_XTAL_HZ<<22)/RTL_DEVICE_RATE_HZ)&0x0ffffffcU;
  demod(d,1,0x9f,(uint16_t)(ratio>>16),2);demod(d,1,0xa1,(uint16_t)ratio,2);
  demod(d,1,0x3f,0,1);demod(d,1,0x3e,0,1);
  demod(d,1,1,0x14,1);demod(d,1,1,0x10,1);
  /* Set GPIO0 low before making it an output: never pulse bias-T high. */
  uint8_t value=read_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_OUTPUT);
  write_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_OUTPUT,value&~1U,1);
  value=read_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_DIRECTION);
  write_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_DIRECTION,value&~1U,1);
  value=read_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_ENABLE);
  write_reg(d,RTL_BLOCK_SYSTEM,RTL_GPIO_ENABLE,value|1U,1);
  write_reg(d,RTL_BLOCK_USB,RTL_USB_ENDPOINT_CONTROL,0x1002,2);
  write_reg(d,RTL_BLOCK_USB,RTL_USB_ENDPOINT_CONTROL,0,2);
  return d->error;
fail:
  if(!d->error)d->error=-1;
  return d->error;
}
