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

"""Capture dashboard geometry using shared cards and scrolling."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
QUEUE_INCLUDE=ROOT/"firmware_p4/components/Service/wifi/include"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"wifi-capture-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/wifi/wifi_handshake_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
(WORK/"esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
def function(signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "esp_log.h"
#include "wifi_capture_queue.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define EXT_RAM_BSS_ATTR
typedef int menu_component_t;
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index('#define CONTENT_MARGIN'):source.index('EXT_RAM_BSS_ATTR static')]
code+="lv_obj_t *s_screen,*s_body,*s_channel_label,*s_status,*s_summary,*s_saved_count,*s_saved_size,*s_pair_badge,*s_pmkid_badge,*s_observed,*s_log,*s_queue_status;\n"
for signature in ('static lv_obj_t *make_label(', 'static lv_obj_t *make_card(', 'static lv_obj_t *make_pair_row('):code+=function(signature)
start=source.index('  s_body = lv_obj_create(s_screen);',source.index('void ui_wifi_handshake_open'))
end=source.index('  memset(&s_scroll',start)
code+='static void build(void) {\n'+source[start:end]+'return;\ncleanup: assert(0);\n}\n'
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);build();lv_obj_update_layout(s_screen);
  char queue_prefix[32];snprintf(queue_prefix,sizeof(queue_prefix),"Queue: 0/%u",(unsigned)WIFI_CAPTURE_QUEUE_CAPACITY);
  assert(strstr(lv_label_get_text(s_queue_status),queue_prefix)!=NULL);
  lv_area_t body;lv_obj_get_coords(s_body,&body);assert(body.y1==UI_CHROME_HEADER_H);assert(body.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  for(unsigned i=0;i<lv_obj_get_child_count(s_body);++i){lv_area_t a;lv_obj_get_coords(lv_obj_get_child(s_body,i),&a);assert(a.x1>=body.x1&&a.x2<=body.x2);}
  lv_label_set_text(s_saved_size,"4294967295 bytes on SD");lv_label_set_text(s_log,"A long saved capture filename that wraps without hiding the storage summary or footer.");
  ui_scroll_move(s_body,100000);lv_obj_update_layout(s_screen);assert(lv_obj_get_scroll_y(s_body)>0);
  ui_scroll_reveal(lv_obj_get_parent(s_queue_status));lv_obj_update_layout(s_screen);lv_area_t storage;lv_obj_get_coords(lv_obj_get_parent(s_queue_status),&storage);assert(storage.y2<=body.y2);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: capture dashboard shared cards, wrapped storage text, scroll and chrome bounds in both orientations/themes");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",QUEUE_INCLUDE,UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
