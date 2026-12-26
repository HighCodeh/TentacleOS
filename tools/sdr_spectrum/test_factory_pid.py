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

"""Verify the generated factory-PID adaptation without bypassing tuner checks."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
UPSTREAM=ROOT/'tools/dependencies/build/managed_components/esp_rtl_sdr'
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory)
    generated=work/'driver.cpp'
    subprocess.run(['python3',str(ROOT/'tools/sdr_spectrum/prepare.py'),str(UPSTREAM/'src/esp_rtl_sdr.cpp'),str(generated)],check=True)
    text=generated.read_text()
    identity=text[text.index('static RtlProfileId identify_profile('):text.index('/** Probe address;')]
    profile=(UPSTREAM/'private/rtl_profile.hpp').read_text()
    profile=profile[profile.index('/** Internal profile'):profile.index('inline const char *rtl_profile_name')]
    fixture=r"""
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
enum {ESP_RTL_SDR_PROFILE_UNKNOWN,ESP_RTL_SDR_PROFILE_BLOG_V4,ESP_RTL_SDR_PROFILE_BLOG_V3,ESP_RTL_SDR_PROFILE_NOOELEC_SMART_V5,ESP_RTL_SDR_PROFILE_BLOG_V4L,ESP_RTL_SDR_PROFILE_E4000};
"""+profile+r"""
constexpr uint16_t kVid=0x0bda,kPid=0x2838;
constexpr int USB_SPEED_HIGH=2;
struct esp_rtl_sdr_handle {};
struct usb_device_desc_t {uint16_t idVendor,idProduct;};
struct usb_device_info_t {const char *str_desc_manufacturer,*str_desc_product,*str_desc_serial_num;int speed;};
struct esp_rtl_sdr_device_info_t {uint16_t vid,pid;bool high_speed,present;char manufacturer[48],product[48],serial[32];};
using usb_device_handle_t=void*;
static bool matched;
static int probes;
static void str_desc_ascii(const char*s,char*d,size_t n){std::snprintf(d,n,"%s",s);}
static int probe_blog_v3_tuner(esp_rtl_sdr_handle*,void*,RtlProfileProbeResult*p){++probes;p->completed=matched;p->chip_id=matched?0x96:0;return 0;}
static int probe_e4000_tuner(esp_rtl_sdr_handle*,void*,RtlProfileProbeResult*){return 0;}
"""+identity+r"""
int main(){
 usb_device_info_t info={"Realtek","RTL2832U","test",USB_SPEED_HIGH};
 for(uint16_t pid:{uint16_t(0x2832),uint16_t(0x2838)}){
  usb_device_desc_t d={kVid,pid};esp_rtl_sdr_device_info_t out={};
  matched=false;probes=0;
  assert(identify_profile(nullptr,nullptr,&d,&info,&out)==RtlProfileId::Unknown && probes==1);
  matched=true;
  assert(identify_profile(nullptr,nullptr,&d,&info,&out)==RtlProfileId::BlogV3);
  assert(out.vid==kVid && out.pid==pid && out.present && out.high_speed);
 }
 usb_device_desc_t d={kVid,0x1234};esp_rtl_sdr_device_info_t out={};probes=0;
 assert(identify_profile(nullptr,nullptr,&d,&info,&out)==RtlProfileId::Unknown && !probes);
 d={0x1234,0x2832};assert(identify_profile(nullptr,nullptr,&d,&info,&out)==RtlProfileId::Unknown && !probes);
}
"""
    notice='\n'.join('//'+line[1:] for line in Path(__file__).read_text().split('\"\"\"',1)[0].splitlines() if line.startswith('#') and not line.startswith('#!'))+'\n'
    fixture=notice+'#include <initializer_list>\n'+fixture
    (work/'test.cpp').write_text(fixture)
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-const-variable','-fsanitize=address,undefined',str(work/'test.cpp'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
    print('PASS: factory/shared PID, failed tuner probe, unrelated devices and original identity')
