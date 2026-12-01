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

"""Exercise the production charger repair with register and telemetry fault injection."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]
source = (ROOT / 'firmware_p4/components/Drivers/bq25896/bq25896.c').read_text()
def function(name):
    start = source.index(name)
    brace = source.index('{', start)
    end, depth = brace + 1, 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]
functions = function('static esp_err_t pack_write_unlocked(') + '\n' + function('esp_err_t bq25896_restore_confirmed_604858(') + '\n' + function('esp_err_t bq25896_prepare_charge_input(')
functions += '\n' + function('static bool pack_sample_usable(') + '\n' + function('esp_err_t bq25896_configure_lab_charge(')
constants = '\n'.join(line for line in source.splitlines() if line.startswith('#define ') and '\\' not in line)
registers = source[source.index('enum {'):source.index('};', source.index('enum {'))+2]
prefix = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#define CONFIG_HIGHBOY_BOARD_V203 1
#define BQ25896_REGISTER_COUNT 21
#define ESP_OK 0
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_FAIL -1
#include "power_profile.h"
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;
typedef struct {
 bool adc_valid, power_good, otg_enabled, is_recovery_required, charge_enabled;
 unsigned fault_live, part_number, vbat_mv, ts_milli_pct;
 unsigned charge_current_limit_ma, charge_voltage_limit_mv, ichg_ma;
} bq25896_telem_t;
static bq25896_telem_t sample;
static uint8_t regs[0x15];
static int writes, fail_write, drop_write, samples;
static bool locked, fail_post, input_test, host_mode, s_present=true;
static int reads, fail_read;
static bool s_is_recovery_required;
static bool husb320_host_mode(void) {return host_mode;}
static void *s_dev;
static esp_err_t lock_driver(void) { assert(!locked); locked=true; return 0; }
static void unlock_driver(void) { assert(locked); locked=false; }
static void note_i2c_result(int result) { (void)result; }
static esp_err_t read_reg_unlocked(uint8_t reg, uint8_t *value) {
 assert(locked); if(++reads==fail_read)return ESP_FAIL; *value=regs[reg]; return 0;
}
static esp_err_t read_all_unlocked(uint8_t *out, uint8_t *latched) {
 for(unsigned i=0;i<sizeof(regs);i++){int error=read_reg_unlocked(i,&out[i]);if(error)return error;}
 *latched=out[12];return 0;
}
static esp_err_t i2c_master_transmit(void *dev, const uint8_t *data, size_t size, int timeout) {
 (void)dev; (void)timeout; assert(locked && size==2);
 assert(data[0]!=0x14);
 assert(data[0]!=3 || !(data[1]&0x30));
 if(input_test)assert(data[0]==0x0d);
 else if(data[0]!=3) assert(!(regs[3]&0x10));
 ++writes;
 if(writes==fail_write) return ESP_FAIL;
 if(writes!=drop_write) regs[data[0]]=data[1];
 return ESP_OK;
}
static esp_err_t bq25896_read_telemetry(bq25896_telem_t *out) {
 *out=sample;
 if(++samples>1) {
   if(fail_post) return ESP_FAIL;
   out->charge_current_limit_ma=(regs[4]&127)*64;
   out->charge_voltage_limit_mv=3840+(regs[6]>>2)*16;
   out->charge_enabled=(regs[3]&0x10)!=0;
 }
 return 0;
}
"""
suffix = r"""
static void reset(void) {
 memset(regs,0,sizeof(regs));
 sample=(bq25896_telem_t){.adc_valid=true,.power_good=true,.vbat_mv=3800,.ts_milli_pct=54000};
 writes=fail_write=drop_write=samples=reads=fail_read=0; locked=fail_post=host_mode=s_is_recovery_required=false;
}
int main(void) {
 reset(); input_test=true;
 regs[3]=0x10;regs[0xb]=4;regs[0xd]=0x9a;
 bool changed=false;
 assert(bq25896_prepare_charge_input(&changed)==ESP_OK && changed && regs[0xd]==0x93 && regs[3]==0x10 && writes==1 && !locked);
 assert(bq25896_prepare_charge_input(&changed)==ESP_OK && !changed && writes==1);
 assert(bq25896_prepare_charge_input(NULL)==ESP_ERR_INVALID_ARG);
 for(int mode=0;mode<4;mode++) {
  regs[0xd]=0x9a;host_mode=(mode==0);s_present=(mode!=1);
  regs[3]=(mode==2?0x20:0x10);regs[0xb]=(mode==3?0:4);
  assert(bq25896_prepare_charge_input(&changed)==ESP_ERR_INVALID_STATE && !changed && writes==1 && !locked);
 }
 host_mode=false;s_present=true;regs[3]=0x10;regs[0xb]=4;
 for(int failure=1;failure<=5;failure++) {
  reads=0;fail_read=failure;regs[0xd]=0x9a;
  assert(bq25896_prepare_charge_input(&changed)==ESP_FAIL && !changed && !locked);
 }
 fail_read=0;writes=0;fail_write=1;regs[0xd]=0x9a;
 assert(bq25896_prepare_charge_input(&changed)==ESP_FAIL && !changed && !locked);
 writes=0;fail_write=0;drop_write=1;regs[0xd]=0x9a;
 assert(bq25896_prepare_charge_input(&changed)==ESP_ERR_INVALID_RESPONSE && !changed && !locked);
 input_test=false;
 reset();sample.charge_current_limit_ma=384;sample.charge_voltage_limit_mv=4176;
 regs[3]=0x10;regs[4]=6;regs[6]=0x56;regs[7]=0x89;regs[11]=4;
 uint8_t original[sizeof(regs)];memcpy(original,regs,sizeof(regs));
 assert(bq25896_configure_lab_charge(true)==ESP_OK && regs[4]==15 && !(regs[3]&0x10));
 for(unsigned i=0;i<sizeof(regs);i++)if(i!=3 && i!=4)assert(regs[i]==original[i]);
 sample.power_good=false;
 assert(bq25896_configure_lab_charge(false)==ESP_OK && regs[4]==6 && !(regs[3]&0x10));
 for(unsigned veto=0;veto<10;veto++) {
  reset();sample.charge_current_limit_ma=384;sample.charge_voltage_limit_mv=4176;
  regs[4]=6;regs[7]=0x89;regs[11]=4;
  if(veto==0)sample.adc_valid=false;
  if(veto==1)sample.power_good=false;
  if(veto==2)sample.vbat_mv=3000;
  if(veto==3)sample.vbat_mv=4201;
  if(veto==4)sample.ts_milli_pct=49000;
  if(veto==5)sample.fault_live=1;
  if(veto==6)host_mode=true;
  if(veto==7)regs[3]=0x20;
  if(veto==8)s_is_recovery_required=true;
  if(veto==9)regs[7]=0;
  assert(bq25896_configure_lab_charge(true)!=ESP_OK && regs[4]==6 && !(regs[3]&0x10));
 }
 for(unsigned failure=1;failure<=2;failure++) {
  reset();sample.charge_current_limit_ma=384;sample.charge_voltage_limit_mv=4176;
  regs[3]=0x10;regs[4]=6;regs[7]=0x89;regs[11]=4;fail_write=failure;
  assert(bq25896_configure_lab_charge(true)!=ESP_OK && !(regs[3]&0x10));
  reset();sample.charge_current_limit_ma=384;sample.charge_voltage_limit_mv=4176;
  regs[3]=0x10;regs[4]=6;regs[7]=0x89;regs[11]=4;drop_write=failure;
  assert(bq25896_configure_lab_charge(true)!=ESP_OK && !(regs[3]&0x10));
 }
 assert(power_profile_current_ceiling_ma(POWER_PROFILE_CHARGE_604858)==384);
 assert(power_profile_current_ceiling_ma(POWER_PROFILE_CHARGE_604858_LAB)==960);
 reset(); regs[3]=0x10;
 assert(bq25896_restore_confirmed_604858()==0);
 assert(regs[3]==0x0a && regs[4]==6 && regs[5]==0x10 && regs[6]==0x56);
 assert(regs[7]==0x8d && regs[0x0d]==0x93 && !locked);
 int total=writes;
 for(int i=1;i<=total;i++) {
   reset();regs[3]=0x10;fail_write=i;
   assert(bq25896_restore_confirmed_604858()!=0 && !(regs[3]&0x10) && !locked);
   reset();regs[3]=0x10;drop_write=i;
   assert(bq25896_restore_confirmed_604858()!=0 && !(regs[3]&0x10) && !locked);
 }
 reset(); sample.vbat_mv=3000; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.vbat_mv=4201; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.is_recovery_required=true; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.ts_milli_pct=49000; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.power_good=false; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.fault_live=1; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); sample.part_number=1; assert(bq25896_restore_confirmed_604858()!=0 && writes==0);
 reset(); regs[3]=0x20; assert(bq25896_restore_confirmed_604858()!=0);
 reset(); fail_post=true; assert(bq25896_restore_confirmed_604858()!=0 && !(regs[3]&0x10));
 puts("PASS: production lab charge enable/disable, guards and unchanged unrelated registers; charge repair, disabled-charge ordering, exact limits, write/readback failures and safety guards");
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-charge-repair-') as tmp:
    c = Path(tmp) / 'test.c'
    c.write_text(prefix + '\n' + registers + '\n' + constants + '\n' + functions + '\n' + suffix)
    exe = Path(tmp) / 'test'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I',str(ROOT / 'firmware_p4/components/Drivers/bq25896/include'),str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
