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

"""Verify strongest-first preview with production code, including captured scan order."""
from pathlib import Path
import json, re, subprocess, sys, tempfile
ROOT=Path(__file__).resolve().parents[3]
WARD=ROOT/'firmware_p4/components/Service/wardrive'
records=[]
if len(sys.argv)>1:
    for line in Path(sys.argv[1]).read_text().splitlines():
        if line.startswith('{'):
            record=json.loads(line)
            if record.get('type')=='ap':records.append(record)
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wardrive_preview.h"
static spi_ward_record_t ap(unsigned id,int rssi) {
 spi_ward_record_t result={.bssid={1,2,3,4,5,(uint8_t)id},.rssi=rssi,.channel=6,.authmode=3};
 strcpy((char*)result.ssid,"Nearby network");return result;
}
int main(void) {
 wardrive_preview_t p={0};
 for(unsigned i=0;i<80;i++) { spi_ward_record_t a=ap(i,-20-(int)i);wardrive_preview_add(&p,&a,false); }
 assert(p.count==4);
 for(unsigned i=0;i<4;i++)assert(p.rows[i].rssi==-20-(int)i);
 spi_ward_record_t same=ap(3,-10);wardrive_preview_add(&p,&same,true);
 assert(p.count==4&&p.rows[0].rssi==-10&&p.rows[0].located&&p.bssid[0][5]==3);
 same.rssi=-90;wardrive_preview_add(&p,&same,false);assert(p.rows[0].rssi==-10);
 memset(&p,0,sizeof(p));assert(p.count==0&&!p.rows[0].ssid[0]);
 spi_ward_record_t hidden=ap(20,-40);hidden.ssid[0]=0;wardrive_preview_add(&p,&hidden,false);
 assert(!strcmp(p.rows[0].ssid,"Hidden 04:05:14"));
 spi_ward_record_t unicode=ap(21,-30);memcpy(unicode.ssid,"\xe7\xbd\x91\xe7\xbb\x9c",7);wardrive_preview_add(&p,&unicode,false);
 assert(!strcmp(p.rows[0].ssid,"AP 04:05:15"));
 spi_ward_record_t maximum=ap(22,-25);memset(maximum.ssid,'A',32);maximum.ssid[32]=0;wardrive_preview_add(&p,&maximum,false);
 assert(strlen(p.rows[0].ssid)==32&&p.rows[0].channel==6&&p.rows[0].auth==3);
 CAPTURED_REPLAY
 puts("PASS: strongest-first, duplicate BSSID, empty/new scan, hidden/non-ASCII names, full-length SSID and captured scans");
}
"""
cycles={}
for r in records:cycles.setdefault(r['cycle'],[]).append(r)
replay=[]
for cycle,rows in cycles.items():
    replay.append('memset(&p,0,sizeof(p));')
    for i,r in enumerate(rows):
        replay.append('{spi_ward_record_t a=ap(%d,%d);wardrive_preview_add(&p,&a,false);}'%(i,r['rssi_dbm']))
    for i,value in enumerate(sorted((r['rssi_dbm'] for r in rows),reverse=True)[:4]):
        replay.append('assert(p.rows[%d].rssi==%d);'%(i,value))
code=code.replace('CAPTURED_REPLAY','\n'.join(replay))
proto=(ROOT/'firmware_p4/components/Service/spi_bridge/include/spi_protocol.h').read_text()
record=re.search(r'typedef struct \{\n  uint8_t bssid\[6\], ssid\[33\].*?spi_ward_record_t;',proto,re.S)[0]
with tempfile.TemporaryDirectory(prefix='ward-preview-') as tmp:
    notice=(WARD/'wardrive_preview.c').read_text().split('#include',1)[0]
    d=Path(tmp);(d/'esp_err.h').write_text(notice+'typedef int esp_err_t;\n')
    (d/'spi_protocol.h').write_text(notice+'#pragma once\n#include <stdint.h>\n'+record+'\n')
    (d/'test.c').write_text(notice+code)
    exe=d/'test'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                    '-I'+str(d),'-I'+str(WARD/'include'),'-I'+str(ROOT/'firmware_p4/components/Drivers/usb_gps/include'),
                    str(WARD/'wardrive_preview.c'),str(d/'test.c'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True,timeout=10)
print('Captured scan cycles checked:',len(cycles))
