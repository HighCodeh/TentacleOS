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

"""Exercise the production portrait renderer, redraw recovery and button navigation."""
from pathlib import Path
import subprocess, tempfile
ROOT=Path(__file__).resolve().parents[3]
APP=ROOT/'tools/app_sdk/wardrive/app.c'
NOTICE=APP.read_text().split('#include',1)[0]
code=r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "tos_api.h"
#undef memcpy
#undef memset
#define memcpy ward_memcpy
#define memset ward_memset
#include "APP_SOURCE"
#undef memcpy
#undef memset
static uint16_t panel[240*320];
static unsigned blits,full_blits,start_calls,stop_calls,pause_calls;
static esp_err_t draw_result;
static esp_err_t blit(const void *src,int32_t x,int32_t y,int32_t w,int32_t h){
 assert(x>=0&&y>=0&&w>0&&h>0&&x+w<=240&&y+h<=320);
 blits++;if(draw_result!=ESP_OK)return draw_result;
 if(w==240&&h==320)full_blits++;
 for(int32_t r=0;r<h;r++)memcpy(panel+(y+r)*240+x,(const uint16_t*)src+r*w,(size_t)w*2);
 return ESP_OK;
}
static esp_err_t start(uint8_t band){assert(band<3);start_calls++;return ESP_OK;}
static esp_err_t stop(void){stop_calls++;return ESP_OK;}
static esp_err_t pause_test(bool p){(void)p;pause_calls++;return ESP_OK;}
static void key(uint8_t k){tos_ui_event_t e={.key=k,.action=TOS_KEY_PRESS};input(&e);}
int main(void){
 static const tos_ui_api_t ui={.canvas_blit=blit};
 static const tos_wardrive_api_t ward={.start=start,.stop=stop,.pause=pause_test};
 static const tos_api_t api={.ui=&ui,.wardrive=&ward};s_api=&api;
 s_frame=calloc(240*320,2);s_previous=calloc(240*320,2);assert(s_frame&&s_previous);
 render();assert(present()==ESP_OK&&full_blits==1);assert(!memcmp(panel,s_frame,sizeof(panel)));
 // Repaint an unchanged area as a system overlay/wake can do. A periodic full
 // update must restore it even though the application's pixels are unchanged.
 panel[0]^=0xffff;for(unsigned i=0;i<FULL_REFRESH_TICKS;i++)assert(present()==ESP_OK);
 assert(full_blits==2&&!memcmp(panel,s_frame,sizeof(panel)));
 s_status.running=true;s_status.unique=123;s_status.saved=9876;
 strcpy(s_status.rows[0].ssid,"Nearby AP");s_status.rows[0].rssi=-32;
 strcpy(s_status.rows[1].ssid,"12345678901234567890123456789012");s_status.rows[1].rssi=-79;
 render();assert(present()==ESP_OK);assert(!memcmp(panel,s_frame,sizeof(panel)));
 // A failed packed delta corrupts the scratch copy; retry must use a full frame.
 s_status.saved++;render();draw_result=ESP_ERR_TIMEOUT;
 assert(present()==ESP_ERR_TIMEOUT&&!s_previous_valid);
 draw_result=ESP_OK;unsigned prior=full_blits;assert(present()==ESP_OK);
 assert(full_blits==prior+1&&!memcmp(panel,s_frame,sizeof(panel)));
 s_status.running=false;key(TOS_KEY_LEFT);assert(s_menu);
 key(TOS_KEY_RIGHT);assert(s_band==1);key(TOS_KEY_BACK);assert(!s_menu&&!s_exit);
 key(TOS_KEY_OK);assert(start_calls==1&&s_opened&&s_status.running);
 key(TOS_KEY_RIGHT);assert(s_details);render();assert(present()==ESP_OK);
 key(TOS_KEY_BACK);assert(!s_details&&stop_calls==0);
 tos_wardrive_snapshot_t next=s_status;
 next.has_fix=true;next.latitude_e7=-225000000;next.longitude_e7=1141250000;next.hdop_tenth=12;
 accept_snapshot(&next);assert(s_last_fix_valid&&s_last_latitude_e7==-225000000);
 next.has_fix=false;next.latitude_e7=next.longitude_e7=0;
 accept_snapshot(&next);assert(!s_status.has_fix&&s_last_fix_valid&&s_last_longitude_e7==1141250000);
 key(TOS_KEY_OK);assert(pause_calls==1);key(TOS_KEY_BACK);assert(stop_calls==1&&s_status.stopping);
 key(TOS_KEY_OK);key(TOS_KEY_BACK);assert(start_calls==1&&stop_calls==1&&!s_exit);
 next.running=false;next.stopping=false;next.located=9;accept_snapshot(&next);s_details=true;
 assert(s_finished&&!s_opened&&s_last_fix_valid&&s_last_hdop_tenth==12);
 render();assert(present()==ESP_OK&&!memcmp(panel,s_frame,sizeof(panel)));
 key(TOS_KEY_BACK);assert(!s_details);key(TOS_KEY_OK);
 assert(start_calls==2&&!s_last_fix_valid&&!s_finished&&s_opened);
 next=(tos_wardrive_snapshot_t){0};accept_snapshot(&next);assert(!s_last_fix_valid);
 key(TOS_KEY_BACK);assert(s_exit);
 free(s_previous);free(s_frame);return 0;
}
""".replace('APP_SOURCE',str(APP))
with tempfile.TemporaryDirectory() as tmp:
 d=Path(tmp);(d/'test.c').write_text(NOTICE+code)
 subprocess.run(['clang','-std=c11','-g','-fno-builtin','-fsanitize=undefined',
 '-I'+str(ROOT/'firmware_p4/components/Service/app_runtime/include'),str(d/'test.c'),'-o',str(d/'test')],check=True)
 subprocess.run([str(d/'test')],check=True)
print('Wardrive UI: portrait bounds, delta/full redraw, timeout recovery, navigation and stop passed')
