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

"""Exercise actual Host Link event framing versus console chunk boundaries."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_p4/components/Service/host_link/host_link.c').read_text()
function=extract(source,'static void emit_log_frame(')
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef int host_log_source_t;
typedef int host_log_level_t;
#define HOST_LINK_LOG_TEXT_MAX 240
#define HOST_TYPE_LOG 4
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
static int s_state_lock;
static void *s_writer,*s_ble_writer=(void*)1;
static bool enabled=true;
static bool host_settings_log_over_ble_enabled(void){return enabled;}
static char text[1024];static size_t used,frames;
static void emit_frame(uint32_t gen,int type,int cat,int op,const uint8_t *p,uint16_t n){
 assert(gen==42&&type==HOST_TYPE_LOG&&cat==0&&op==0);
 assert(n>=2&&n<=242&&p[0]==0&&p[1]==1);
 memcpy(text+used,p+2,n-2);used+=n-2;frames++;
}
FUNCTION
int main(void){
 emit_log_frame(42,0,1,"Inpu",4,false);emit_log_frame(42,0,1,"t\n",2,false);
 emit_log_frame(42,0,1,"W: event",8,true);emit_log_frame(42,0,1,"I: next\n",8,true);
 assert(used==23&&!memcmp(text,"Input\nW: event\nI: next\n",23));
 used=frames=0;char full[240];memset(full,'x',240);
 emit_log_frame(42,0,1,full,240,true);assert(used==241&&frames==2&&text[240]=='\n');assert(!memcmp(text,full,240));
 used=frames=0;emit_log_frame(42,0,1,full,240,false);assert(used==240&&frames==1);
 used=frames=0;s_writer=s_ble_writer;enabled=false;
 emit_log_frame(42,0,1,"hidden",6,true);assert(!frames);
 emit_log_frame(42,0,1,"console",7,false);assert(used==7&&frames==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='log-boundaries-') as directory:
 p=Path(directory)/'test.c';binary=Path(directory)/'test'
 notice='\n'.join('//'+line[1:] for line in Path(__file__).read_text().splitlines()[1:15])+'\n'
 p.write_text(notice+fixture.replace('FUNCTION',function))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p),'-o',str(binary)],check=True)
 subprocess.run([str(binary)],check=True)
print('Log event terminators, full frames, console fragments and BLE gating passed')
