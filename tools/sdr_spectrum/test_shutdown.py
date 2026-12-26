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

"""Exercise the generated shutdown code with immediate/deferred USB release."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / 'tools/dependencies/build/managed_components/esp_rtl_sdr'
with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    generated = work / 'driver.cpp'
    subprocess.run(['python3', str(ROOT/'tools/sdr_spectrum/prepare.py'),
                    str(UPSTREAM/'src/esp_rtl_sdr.cpp'), str(generated)], check=True)
    source = generated.read_text()
    shutdown = source[source.index('struct SessionShutdown {'):source.index('static esp_err_t session_release')]
    fixture = r"""
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
using esp_err_t = int;
using TickType_t = unsigned;
constexpr int ESP_OK=0, ESP_ERR_INVALID_STATE=0x103, ESP_ERR_NOT_FINISHED=0x10c;
constexpr int ESP_RTL_SDR_ERR_TIMEOUT=0x107;
#define pdMS_TO_TICKS(x) (x)
struct { bool host_task_run=true, free_requested=false;
 std::atomic<bool> all_devices_free{false}, host_task_exited{false}; } s_usb_session;
static unsigned ticks;
static int mode, power_calls, free_calls, drains, uninstalls;
static bool root_on;
static esp_err_t usb_host_lib_set_root_port_power(bool on) {
 assert(!on); ++power_calls; if(mode==2)return ESP_ERR_INVALID_STATE;
 root_on=false; return ESP_OK;
}
static esp_err_t usb_host_device_free_all() {
 assert(!root_on); ++free_calls;
 return (mode==1 || mode==3)?ESP_ERR_NOT_FINISHED:ESP_OK;
}
static TickType_t xTaskGetTickCount(){return ticks;}
static void vTaskDelay(unsigned n) {
 ticks+=n;
 if(mode==1)s_usb_session.all_devices_free=true;
 if(!s_usb_session.host_task_run)s_usb_session.host_task_exited=true;
}
static esp_err_t usb_host_lib_handle_events(unsigned wait,uint32_t *flags) {
 assert(wait==0 && !s_usb_session.host_task_run && s_usb_session.host_task_exited);
 ++drains; *flags=0;return ESP_OK;
}
static esp_err_t usb_host_uninstall(){assert(drains>0 && !root_on); ++uninstalls;return mode==4 && uninstalls==1?ESP_ERR_INVALID_STATE:ESP_OK;}
"""
    harness = r"""
int main() {
 for(mode=0;mode<5;++mode) {
  s_usb_session.host_task_run=true;s_usb_session.free_requested=false;
  s_usb_session.all_devices_free=false;s_usb_session.host_task_exited=false;
  ticks=0;power_calls=free_calls=drains=uninstalls=0;root_on=true;
  SessionShutdown host;
  esp_err_t err=rtl_usb::shutdown_host(host);
  if(mode==4){assert(err==ESP_ERR_INVALID_STATE);err=rtl_usb::shutdown_host(host);assert(err==ESP_OK && uninstalls==2 && free_calls==1);continue;}
  if(mode<2){assert(err==ESP_OK && uninstalls==1 && !s_usb_session.host_task_run);}
  else {assert(err!=ESP_OK && uninstalls==0 && s_usb_session.host_task_run);}
  if(mode==2)assert(free_calls==0);
 }
 puts("PASS: empty and deferred device release; root-port failure and pending-device timeout retain ownership");
}
"""
    (work/'esp_err.h').write_text('#pragma once\n')
    (work/'test.cpp').write_text(fixture+'\n#include "rtl_usb_shutdown.hpp"\n'+shutdown+harness)
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-I'+str(work),'-I'+str(UPSTREAM/'private'),
                    str(work/'test.cpp'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
