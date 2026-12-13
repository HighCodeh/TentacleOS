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

"""Run the production read-only diagnostics adapter with bounded host fixtures."""
from pathlib import Path
import re
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_diag.c').read_text()
source=re.sub(r'^#include.*$', '', source, flags=re.M)
fixture=r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ESP_LOGD(tag,...) ((void)(tag))
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_BUSY 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_HOST_DIAGNOSTICS 0x61
#define SPI_ID_HOST_BOOT_MAP 0x62
#define SPI_ID_HOST_LAST_CRASH 0x63
#define SPI_ID_HOST_BATTERY_STATUS 0x65
#define BOOT_REPORT_MAX_STAGES 24
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_DMA 4
typedef struct{const char *name;bool required;int result;}boot_stage_t;
typedef struct{int reason;bool has_coredump,crash;char task[16];uint32_t pc,mcause,mtval,ra,sp;}crash_info_t;
typedef struct {bool current_valid,voltage_valid,gauge_valid,requested;int soc;uint16_t battery_voltage_mv;int16_t battery_current_ma;int64_t sampled_at_us;const char *status;} battery_charge_snapshot_t;
static bool battery_valid=true;
static battery_charge_snapshot_t battery={.current_valid=true,.voltage_valid=true,.requested=true,.soc=73,.battery_voltage_mv=3900,.battery_current_ma=-120,.sampled_at_us=122000000,.status="Discharging"};
static bool battery_service_get_charge(battery_charge_snapshot_t *out){*out=battery;return battery_valid;}
static uint16_t battery_service_charge_limit(void){return 500;}
static uint16_t battery_service_effective_charge_limit(void){return 448;}
static bool temperature_valid=true;
static float temperature=42.125f;
static bool sys_metrics_die_temp_c(float *out){*out=temperature;return temperature_valid;}
static bool has_crash=true;
static int count=2;
static boot_stage_t stages[24]={{"i2c",true,0},{"sd",false,-1}};
static crash_info_t crash={.reason=4,.has_coredump=true,.crash=true,.task="ui0",.pc=0xffffffffU,.mcause=17};
static bool spi_bridge_is_alive(void){return true;}
static bool boot_report_in_bootloop(void){return false;}
static bool boot_report_all_required_ok(void){return true;}
static int64_t esp_timer_get_time(void){return 123000000;}
static uint32_t heap_caps_get_free_size(unsigned caps){return caps*1000;}
static uint32_t heap_caps_get_largest_free_block(unsigned caps){return caps*500;}
static uint32_t heap_caps_get_minimum_free_size(unsigned caps){return caps*100;}
static uint32_t boot_report_boot_count(void){return 10;}
static uint32_t boot_report_panic_total(void){return 2;}
static uint32_t boot_report_abnormal_boots(void){return 1;}
static const boot_stage_t *boot_report_stages(int *out_count){*out_count=count;return stages;}
static const crash_info_t *boot_report_crash(void){return has_crash?&crash:NULL;}
static const char *boot_report_reason_str(int reason){assert(reason==4);return "Watchdog";}
static uint32_t u32(const uint8_t *p){uint32_t value;memcpy(&value,p,4);return value;}
"""
tests=r"""
int main(void){
 uint8_t output[2048];uint16_t length;
 memset(output,0xa5,sizeof(output));
 assert(host_diag_handle(0x61,NULL,0,output,sizeof(output),&length)==0&&length==48);
 assert(output[0]==1&&output[1]==5&&u32(output+4)==123&&u32(output+8)==1000&&u32(output+44)==1&&output[48]==0xa5);
 for(unsigned capacity=0;capacity<48;capacity++)assert(host_diag_handle(0x61,NULL,0,output,capacity,&length)!=0&&length==0);
 assert(host_diag_handle(0x62,NULL,0,output,sizeof(output),&length)==0&&length==18);assert(output[0]==2&&output[1]==1&&u32(output+2)==0&&output[6]==3&&!memcmp(output+7,"i2c",3));assert(output[10]==0&&u32(output+11)==0xffffffffU&&output[15]==2);
 for(unsigned capacity=0;capacity<18;capacity++)assert(host_diag_handle(0x62,NULL,0,output,capacity,&length)!=0&&length==0);
 count=24;for(int n=0;n<count;n++){stages[n].name="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ01234567890123456789";}assert(host_diag_handle(0x62,NULL,0,output,sizeof(output),&length)==0&&length==1+24*69);
 count=25;assert(host_diag_handle(0x62,NULL,0,output,sizeof(output),&length)!=0);count=0;assert(host_diag_handle(0x62,NULL,0,output,sizeof(output),&length)==0&&length==1);
 assert(host_diag_handle(0x63,NULL,0,output,sizeof(output),&length)==0&&length==35);assert(output[0]==3&&output[1]==4&&u32(output+2)==0xffffffffU&&output[22]==3&&output[23]==8&&!memcmp(output+24,"ui0Watchdog",11));
 for(unsigned capacity=0;capacity<35;capacity++)assert(host_diag_handle(0x63,NULL,0,output,capacity,&length)!=0&&length==0);
 has_crash=false;assert(host_diag_handle(0x63,NULL,0,output,sizeof(output),&length)==SPI_STATUS_BUSY);
 assert(host_diag_handle(0x61,output,1,output,sizeof(output),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_diag_handle(0x61,NULL,0,NULL,sizeof(output),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_diag_handle(0x61,NULL,0,output,sizeof(output),NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_diag_handle(0x99,NULL,0,output,sizeof(output),&length)==SPI_STATUS_UNSUPPORTED);
 assert(host_diag_handle(0x65,NULL,0,output,sizeof(output),&length)==0&&length==28);
 assert(output[0]==1&&output[1]==31&&output[2]==73&&u32(output+12)==1000&&output[16]==11);
 int16_t current;memcpy(&current,output+6,2);assert(current==-120);
 for(unsigned capacity=0;capacity<28;capacity++)assert(host_diag_handle(0x65,NULL,0,output,capacity,&length)!=0&&length==0);
 battery_valid=false;battery.current_valid=false;battery.voltage_valid=false;battery.sampled_at_us=0;battery.status=NULL;
 assert(host_diag_handle(0x65,NULL,0,output,sizeof(output),&length)==0&&output[1]==16&&output[2]==255&&u32(output+12)==UINT32_MAX);
 uint8_t request=2;
 assert(host_diag_handle(0x61,&request,1,output,sizeof(output),&length)==0&&length==52);
 assert(output[0]==2&&output[1]==13&&(int32_t)u32(output+48)==42125);
 temperature=-4.5f;assert(host_diag_handle(0x61,&request,1,output,sizeof(output),&length)==0&&(int32_t)u32(output+48)==-4500);
 temperature=NAN;assert(host_diag_handle(0x61,&request,1,output,sizeof(output),&length)==0&&output[1]==5&&u32(output+48)==0);
 temperature_valid=false;assert(host_diag_handle(0x61,&request,1,output,sizeof(output),&length)==0&&output[1]==5);
 for(unsigned capacity=0;capacity<52;capacity++)assert(host_diag_handle(0x61,&request,1,output,capacity,&length)!=0&&length==0);
 assert(host_diag_handle(0x61,NULL,1,output,sizeof(output),&length)!=0);
 assert(host_diag_handle(0x65,&request,1,output,sizeof(output),&length)!=0);
 puts("Diagnostics adapter wire layout and response bounds passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(fixture+source+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
