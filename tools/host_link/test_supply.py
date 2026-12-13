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

"""Validate cached supply telemetry and suppression of stale/invalid ADC data."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-supply-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("")
    (p/"esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
    (p/"battery_service.h").write_text("#include <stdbool.h>\n#include <stdint.h>\ntypedef struct {bool adc_valid,power_good,otg_enabled,input_current_dpm,input_voltage_dpm,thermal_regulation,hiz_enabled;uint8_t vbus;uint16_t input_current_limit_ma,effective_input_limit_ma,vbus_mv,vsys_mv,input_voltage_limit_mv,boost_current_limit_ma,boost_voltage_mv;} bq25896_telem_t;\ntypedef struct {int64_t sampled_at_us;bq25896_telem_t charger;} battery_charge_snapshot_t;bool battery_service_get_charge(battery_charge_snapshot_t*);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED};\n#define SPI_ID_HOST_SUPPLY_STATUS 0x85\n")
    (p/"test.c").write_text(r"""
#include "host_link_supply.h"
#include "battery_service.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static bool valid=true;static int calls;static int64_t now=2000000;
static battery_charge_snapshot_t data={.sampled_at_us=1000000,.charger={.adc_valid=true,.power_good=true,.vbus=1,.input_current_limit_ma=900,.effective_input_limit_ma=850,.vbus_mv=5000,.vsys_mv=3900,.input_voltage_limit_mv=4500,.boost_current_limit_ma=1400,.boost_voltage_mv=4998}};
bool battery_service_get_charge(battery_charge_snapshot_t *out){calls++;*out=data;return valid;}
int64_t esp_timer_get_time(void){return now;}
static uint16_t u16(uint8_t *b){uint16_t x;memcpy(&x,b,2);return x;}
static uint32_t u32(uint8_t *b){uint32_t x;memcpy(&x,b,4);return x;}
int main(void){uint8_t out[23];uint16_t length;memset(out,0xAA,sizeof(out));
 assert(host_supply_handle(0x85,0,0,out,22,&length)==0&&length==22&&out[1]==7&&out[2]==1&&out[22]==0xAA);assert(u16(out+4)==900&&u16(out+6)==850&&u16(out+8)==5000&&u32(out+18)==1000);
 data.charger.adc_valid=false;assert(host_supply_handle(0x85,0,0,out,22,&length)==0&&out[1]==5&&u16(out+8)==0&&u16(out+10)==0&&u16(out+4)==900);
 valid=false;assert(host_supply_handle(0x85,0,0,out,22,&length)==0);for(int i=1;i<18;i++)assert(out[i]==0);assert(u32(out+18)==1000);
 data.sampled_at_us=3000000;assert(host_supply_handle(0x85,0,0,out,22,&length)==0&&u32(out+18)==UINT32_MAX);
 data.sampled_at_us=1;now=INT64_MAX;assert(host_supply_handle(0x85,0,0,out,22,&length)==0&&u32(out+18)==UINT32_MAX);
 int previous=calls;assert(host_supply_handle(0x85,0,1,out,22,&length)==SPI_STATUS_INVALID_ARG&&length==0);assert(host_supply_handle(0x85,0,0,out,21,&length)==SPI_STATUS_INVALID_ARG);assert(host_supply_handle(0x85,0,0,0,22,&length)==SPI_STATUS_INVALID_ARG);assert(host_supply_handle(0x85,0,0,out,22,0)==SPI_STATUS_INVALID_ARG);assert(host_supply_handle(0x84,0,0,out,22,&length)==SPI_STATUS_UNSUPPORTED&&calls==previous);
 return 0;
}
""")
    subprocess.run(["clang","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_supply.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("Supply cached validity, bounds and age saturation passed")
