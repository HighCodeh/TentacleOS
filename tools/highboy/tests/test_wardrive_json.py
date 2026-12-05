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

"""Parse complete production JSONL records, especially dates on days 1 through 9."""
from pathlib import Path
import json,subprocess,tempfile,sys
ROOT=Path(__file__).resolve().parents[3]
source=Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/'firmware_p4/components/Service/wardrive/wardrive.c'
text=source.read_text();begin=text.index('    char hex[65], position[256], line[WARD_LINE_BYTES];');end=text.index('    if (length < 0',begin)
formatter=text[begin:end]
code=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "wardrive_gps.h"
#define WARD_LINE_BYTES 1024
#define WARDRIVE_GPS_USB 1
typedef struct { uint8_t ssid[33],bssid[6],channel,authmode;int8_t rssi; } ap_t;
typedef struct {ap_t ap;wardrive_fix_t fix;uint32_t id,cycle,scan_start_ms,scan_end_ms;bool located;unsigned source;} observation_t;
static struct {unsigned long session_id;} s_status={42};
static void emit(observation_t *o){
FORMATTER
assert(length>0&&length<sizeof(line));fputs(line,stdout);
}
int main(void){
 observation_t o={.ap={.ssid="test",.bssid={1,2,3,4,5,6},.channel=6,.authmode=3,.rssi=-42},.id=1,.cycle=1,.source=WARDRIVE_GPS_USB,.located=true,.fix={.latitude=-22.5,.longitude=114.125,.altitude=12.3,.hdop=1.2,.satellites=7,.epoch_ms=123000,.received_ms=125000}};
 uint32_t dates[]={10126,11226,90126,91126,100126,311226};
 for(unsigned i=0;i<sizeof(dates)/sizeof(dates[0]);i++){o.fix.date=dates[i];emit(&o);}
 memset(o.ap.ssid,'A',32);o.ap.ssid[32]=0;emit(&o);o.located=false;emit(&o);return 0;
}
""".replace('FORMATTER',formatter)
with tempfile.TemporaryDirectory(prefix='ward-json-') as tmp:
 d=Path(tmp);(d/'test.c').write_text(source.read_text().split('#include',1)[0]+code)
 subprocess.run(['cc','-D_POSIX_C_SOURCE=200809L','-std=c11','-fsanitize=undefined','-I'+str(ROOT/'firmware_p4/components/Service/wardrive/include'),str(d/'test.c'),'-o',str(d/'test')],check=True)
 output=subprocess.check_output([str(d/'test')],text=True)
 records=[json.loads(line) for line in output.splitlines()]
 assert [r['position']['date_ddmmyy'] for r in records[:6]]==[10126,11226,90126,91126,100126,311226]
 assert all(r['position']['latitude']==-22.5 and r['position']['longitude']==114.125 for r in records[:-1])
 assert len(records[-2]['ssid_hex'])==64 and records[-1]['position'] is None
print('PASS: production JSONL accepts leading-zero dates, full SSID and absent positions without changing numeric schema')
