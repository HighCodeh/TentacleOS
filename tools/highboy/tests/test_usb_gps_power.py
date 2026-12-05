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

"""Exercise the real BQ host power path at the new GPS voltage boundaries."""
from pathlib import Path
import re, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[3]
DRIVER=ROOT/'firmware_p4/components/Drivers/bq25896'
source=(DRIVER/'bq25896.c').read_text()
header=(DRIVER/'include/bq25896.h').read_text()
notice=source.split('#include',1)[0]
def function(name):
    match=list(re.finditer(r'(?:static )?(?:esp_err_t|void|const char \*)\s*'+name+r'\([^;{}]*\)\s*\{',source))[-1]
    end=match.end();depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[match.start():end]
constants='\n'.join(x for x in (source+'\n'+header).splitlines() if x.startswith('#define ') and '\\' not in x)
registers=source[source.index('enum {'):source.index('};',source.index('enum {'))+2]
array=re.search(r'static const uint16_t s_boost_current_ma\[.*?\].*?;',source,re.S).group(0)
diag_start=header.index('typedef enum {\n  BQ25896_HOST_STAGE_NONE')
diag_end=header.index('} bq25896_host_diagnostic_t;',diag_start)+len('} bq25896_host_diagnostic_t;')
diag_types=header[diag_start:diag_end]
diag_state='\n'.join(line for line in source.splitlines() if line.startswith(('static portMUX_TYPE s_host_diagnostic_lock','static bq25896_host_diagnostic_t s_host_diagnostic;','static uint32_t s_host_diagnostic_sequence;')))

prefix=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FINISHED 0x10c
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) assert((*lock)++ == 0)
#define portEXIT_CRITICAL(lock) assert(--(*lock) == 0)
static int64_t esp_timer_get_time(void){static int64_t now;return ++now;}
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define GPIO_CHARGER_OTG_PIN 9
#define VBUS_STATUS_OTG 7
typedef struct {bool adc_valid,is_recovery_required,vbus_good;uint16_t vbat_mv;unsigned fault_live;uint8_t raw_status,fault_latched;} bq25896_telem_t;
typedef struct {uint16_t voltage_mv;} bq27220_sample_t;
static bq25896_telem_t sample;
static uint8_t regs[256];static int pin,writes;static bool sink,locked,gauge_valid,boost_bad,boost_cleared;static uint16_t voltage;
static int attach_error,telemetry_error,lock_error,pin_error,fail_read_reg=-1,fail_write;static bool startup_fault,transient_startup_fault;static int fault_reads,fail_fault_read;
static int husb320_host_attached(bool *out){*out=sink;return attach_error;}
static int bq25896_read_telemetry(bq25896_telem_t *out){*out=sample;return telemetry_error;}
static int bq27220_read_electrical(bq27220_sample_t *out){out->voltage_mv=voltage;return gauge_valid ? ESP_OK:ESP_FAIL;}
static int lock_driver(void){assert(!locked);if(lock_error)return lock_error;locked=true;return ESP_OK;}
static void unlock_driver(void){assert(locked);locked=false;}
static int read_reg_unlocked(uint8_t r,uint8_t *out){assert(locked);if(r==fail_read_reg)return ESP_FAIL;if(r==0x0c){fault_reads++;if(fault_reads==fail_fault_read)return ESP_FAIL;if(transient_startup_fault){*out=fault_reads==1?0x40:0;return ESP_OK;}}*out=regs[r];return ESP_OK;}
static int pack_write_unlocked(uint8_t r,uint8_t mask,uint8_t val){assert(locked);writes++;if(writes==fail_write)return ESP_FAIL;regs[r]=(regs[r]&~mask)|(val&mask);return ESP_OK;}
static int gpio_set_level(int p,int value){assert(p==GPIO_CHARGER_OTG_PIN);if(value&&pin_error)return pin_error;pin=value;return ESP_OK;}
static void vTaskDelay(int ticks){assert(ticks>0);regs[0x0b]=boost_bad ? 0:0xe0;if(startup_fault)regs[0x0c]=0x40;if(boost_cleared)regs[3]&=(uint8_t)~0x20;}
static esp_err_t host_power(bool,uint16_t,uint16_t);
"""
suffix=r"""
static void reset(uint16_t mv){memset(regs,0,sizeof(regs));pin=writes=0;sink=true;locked=gauge_valid=boost_bad=boost_cleared=startup_fault=transient_startup_fault=false;fault_reads=fail_fault_read=0;voltage=mv;sample=(bq25896_telem_t){.adc_valid=true,.vbat_mv=mv};attach_error=telemetry_error=lock_error=pin_error=fail_write=0;fail_read_reg=-1;}
int main(void){
 reset(3424);assert(bq25896_host_power_with_limit(true,500)==ESP_ERR_INVALID_STATE && writes==0);
 reset(3424);assert(bq25896_host_power_low_load(true)==ESP_OK && pin==1 && !locked);
 assert(regs[0x0a]==0x70);assert(bq25896_host_power_low_load(false)==ESP_OK && pin==0 && !(regs[3]&0x20));
 reset(3400);assert(bq25896_host_power_low_load(true)==ESP_OK);
 reset(3399);assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && writes==0);
 reset(3600);assert(bq25896_host_power_with_limit(true,500)==ESP_OK);
 reset(3600);assert(bq25896_host_power_with_limit(true,1600)==ESP_ERR_INVALID_ARG && writes==0);
 for(int kind=0;kind<5;kind++){
  reset(3600);if(kind==0)sample.adc_valid=false;if(kind==1)sample.fault_live=0x40;
  if(kind==2)sample.is_recovery_required=true;if(kind==3)sample.vbus_good=true;if(kind==4)sink=false;
  assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && writes==0);
 }
 reset(2304);sample.adc_valid=false;gauge_valid=true;voltage=3420;
 assert(bq25896_host_power_low_load(true)==ESP_OK); // Independent electrical voltage, never fake ADC validity.
 reset(3600);gauge_valid=true;voltage=3300;
 assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && writes==0);
 reset(3600);gauge_valid=true;sample.fault_live=0x10;
 assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && writes==0);
 reset(3600);regs[0x11]=0x80;
 assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && pin==0 && !(regs[3]&0x20));
 reset(3600);boost_bad=true;
 assert(bq25896_host_power_low_load(true)==ESP_ERR_INVALID_STATE && pin==0 && !(regs[3]&0x20));
 bq25896_host_diagnostic_t diagnostic, retained;
 assert(bq25896_host_diagnostic_get(NULL)==ESP_ERR_INVALID_ARG);
 for(int kind=0;kind<18;kind++){
  reset(3952);bq25896_host_stage_t expected=BQ25896_HOST_STAGE_READY;int expected_error=ESP_ERR_INVALID_STATE;
  if(kind==0){sample.adc_valid=false;expected=BQ25896_HOST_STAGE_ADC_INVALID;}
  if(kind==1){sample.vbat_mv=3499;expected=BQ25896_HOST_STAGE_LOW_BATTERY;}
  if(kind==2){sample.fault_live=0x40;sample.fault_latched=0x80;expected=BQ25896_HOST_STAGE_FAULT;}
  if(kind==3){sample.is_recovery_required=true;expected=BQ25896_HOST_STAGE_RECOVERY;}
  if(kind==4){sample.vbus_good=true;expected=BQ25896_HOST_STAGE_EXTERNAL_VBUS;}
  if(kind==5){sink=false;expected=BQ25896_HOST_STAGE_ATTACHMENT;}
  if(kind==6){attach_error=ESP_ERR_TIMEOUT;expected=BQ25896_HOST_STAGE_ATTACHMENT;expected_error=ESP_ERR_TIMEOUT;}
  if(kind==7){telemetry_error=ESP_FAIL;expected=BQ25896_HOST_STAGE_TELEMETRY;expected_error=ESP_FAIL;}
  if(kind==8){lock_error=ESP_ERR_TIMEOUT;expected=BQ25896_HOST_STAGE_DRIVER_LOCK;expected_error=ESP_ERR_TIMEOUT;}
  if(kind==9){regs[0x11]=0x8f;expected=BQ25896_HOST_STAGE_VBUS_RECHECK;}
  if(kind==10){fail_read_reg=0x11;expected=BQ25896_HOST_STAGE_VBUS_RECHECK;expected_error=ESP_FAIL;}
  if(kind==11){fail_write=1;expected=BQ25896_HOST_STAGE_CHARGE_DISABLE;expected_error=ESP_FAIL;}
  if(kind==12){fail_write=2;expected=BQ25896_HOST_STAGE_BOOST_LIMIT;expected_error=ESP_FAIL;}
  if(kind==13){pin_error=ESP_FAIL;expected=BQ25896_HOST_STAGE_OTG_PIN;expected_error=ESP_FAIL;}
  if(kind==14){fail_write=3;expected=BQ25896_HOST_STAGE_OTG_ENABLE;expected_error=ESP_FAIL;}
  if(kind==15){fail_read_reg=0x0b;expected=BQ25896_HOST_STAGE_STARTUP_STATUS;expected_error=ESP_FAIL;}
  if(kind==16){fail_read_reg=0x0c;expected=BQ25896_HOST_STAGE_STARTUP_FAULT;expected_error=ESP_FAIL;}
  if(kind==17){boost_bad=true;expected=BQ25896_HOST_STAGE_STARTUP_VERIFY;}
  assert(bq25896_host_power_with_limit(true,500)==expected_error);
  assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK);
  assert(diagnostic.sequence&&diagnostic.stage==expected&&diagnostic.error==expected_error);
  assert(diagnostic.current_limit_ma==500&&diagnostic.minimum_mv==3500);
  assert(strcmp(bq25896_host_stage_name(diagnostic.stage),"unknown")!=0);
  if(kind==0)assert(!diagnostic.adc_valid&&!diagnostic.voltage_valid&&diagnostic.battery_mv==3952);
  if(kind==2)assert(diagnostic.fault_latched==0x80&&diagnostic.fault_live==0x40);
  if(kind==9)assert(diagnostic.has_reg11&&diagnostic.reg11==0x8f);
  if(kind==15)assert(!diagnostic.has_startup_status);
  if(kind==16)assert(diagnostic.has_startup_status&&!diagnostic.has_startup_fault);
  if(kind==17)assert(diagnostic.has_startup_status&&diagnostic.has_startup_fault&&diagnostic.status==0&&diagnostic.startup_fault==0&&diagnostic.otg_command==1);
  retained=diagnostic;reset(3952);
  assert(bq25896_host_power_with_limit(false,500)==ESP_OK);
  assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK);
  assert(memcmp(&diagnostic,&retained,sizeof(diagnostic))==0);
 }
 reset(3952);startup_fault=true;assert(bq25896_host_power_with_limit(true,500)==ESP_ERR_INVALID_STATE);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_STARTUP_VERIFY&&diagnostic.startup_fault==0x40&&diagnostic.startup_fault_latched==0x40&&diagnostic.otg_command==1&&pin==0&&!(regs[3]&0x20)&&fault_reads==2);
 assert(diagnostic.has_startup_reg03&&(diagnostic.startup_reg03&0x20));
 retained=diagnostic;assert(bq25896_host_power_with_limit(false,500)==ESP_OK);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&memcmp(&diagnostic,&retained,sizeof(diagnostic))==0);
 reset(3944);startup_fault=true;boost_cleared=true;
 assert(bq25896_host_power_with_limit(true,500)==ESP_ERR_INVALID_STATE&&pin==0);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.has_startup_reg03&&!(diagnostic.startup_reg03&0x20));
 reset(3944);startup_fault=true;fail_read_reg=3;
 assert(bq25896_host_power_with_limit(true,500)==ESP_ERR_INVALID_STATE&&pin==0);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&!diagnostic.has_startup_reg03&&diagnostic.startup_fault==0x40);
 reset(3944);transient_startup_fault=true;
 assert(bq25896_host_power_with_limit(true,500)==ESP_OK&&pin==1&&(regs[3]&0x20)&&fault_reads==2);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_READY);
 assert(diagnostic.startup_fault_latched==0x40&&diagnostic.has_startup_fault_latched&&diagnostic.startup_fault==0&&diagnostic.has_startup_fault&&diagnostic.otg_command==1);
 retained=diagnostic;assert(bq25896_host_power_with_limit(false,500)==ESP_OK);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&memcmp(&diagnostic,&retained,sizeof(diagnostic))==0);
 reset(3944);transient_startup_fault=true;fail_fault_read=2;
 assert(bq25896_host_power_with_limit(true,500)==ESP_FAIL&&pin==0&&!(regs[3]&0x20));
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_STARTUP_FAULT);
 assert(diagnostic.has_startup_fault_latched&&diagnostic.startup_fault_latched==0x40&&!diagnostic.has_startup_fault);
 reset(3944);transient_startup_fault=true;boost_bad=true;
 assert(bq25896_host_power_with_limit(true,500)==ESP_ERR_INVALID_STATE&&pin==0&&!(regs[3]&0x20));
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_STARTUP_VERIFY&&diagnostic.startup_fault==0);
 reset(3952);assert(bq25896_host_power_with_limit(true,1600)==ESP_ERR_INVALID_ARG);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_CURRENT_LIMIT);
 reset(3952);assert(bq25896_host_power_with_limit(true,500)==ESP_OK);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.stage==BQ25896_HOST_STAGE_READY&&diagnostic.error==ESP_OK&&diagnostic.otg_command==1);
 assert(strcmp(bq25896_host_stage_name(BQ25896_HOST_STAGE_COUNT),"unknown")==0);
 retained=diagnostic;lock_error=ESP_ERR_TIMEOUT;assert(bq25896_host_power_with_limit(false,500)==ESP_ERR_TIMEOUT);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&memcmp(&diagnostic,&retained,sizeof(diagnostic))==0);
 bq25896_host_diagnostic_t older={.stage=BQ25896_HOST_STAGE_CURRENT_LIMIT},newer={.stage=BQ25896_HOST_STAGE_ATTACHMENT};
 publish_host_diagnostic(&older,true);publish_host_diagnostic(&newer,true);older.stage=BQ25896_HOST_STAGE_FAULT;publish_host_diagnostic(&older,false);
 assert(bq25896_host_diagnostic_get(&diagnostic)==ESP_OK&&diagnostic.sequence==newer.sequence&&diagnostic.stage==newer.stage);
 puts("PASS: unchanged GPS/default guards and boost rollback; all host enable diagnostic stages, latched/live startup faults, failed live read rollback, cleanup retention and attempt ordering");
}
"""
with tempfile.TemporaryDirectory(prefix='usb-gps-power-') as temporary:
 p=Path(temporary);test=p/'test.c';test.write_text(notice+prefix+'\n'+constants+'\n'+registers+'\n'+array+'\n'+diag_types+'\n'+diag_state+'\n'+'\n'.join(function(n) for n in ['bq25896_host_diagnostic_get','bq25896_host_stage_name','publish_host_diagnostic','host_current_code','bq25896_host_power_with_limit','bq25896_host_power_low_load','host_power'])+'\n'+suffix)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',str(test),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True,timeout=10)
