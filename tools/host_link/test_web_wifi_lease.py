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

import subprocess
import tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_web.c').read_text()
start=source.index('res_handle_t host_link_web_get_wifi_lease(void) {')
function=source[start:source.index('\n}',start)+2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
typedef unsigned res_handle_t;
#define RES_HANDLE_NONE 0
#define HOST_LINK_WEB_CONNECTED 3
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
static int s_lock;
static struct {int state;} s_snapshot;
static atomic_bool s_want_active;
static res_handle_t s_wifi_lease;
"""
tests=r"""
int main(void){
 s_wifi_lease=7;s_want_active=true;
 for(int state=0;state<7;state++){s_snapshot.state=state;assert(host_link_web_get_wifi_lease()==(state==HOST_LINK_WEB_CONNECTED?7:0));}
 s_snapshot.state=HOST_LINK_WEB_CONNECTED;s_want_active=false;assert(host_link_web_get_wifi_lease()==0);
 s_want_active=true;s_wifi_lease=0;assert(host_link_web_get_wifi_lease()==0);
 s_wifi_lease=8;assert(host_link_web_get_wifi_lease()==8);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);unit=path/'test.c';unit.write_text(source.split('#include')[0]+fixture+function+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(unit),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Web Wi-Fi lease publication rejects waiting/stopping/retired sessions and replaces old handles')
