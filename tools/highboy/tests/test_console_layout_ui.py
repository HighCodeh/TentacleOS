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

"""Shared console construction and terminal style with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"console-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/dev/dev_console_ui.c").read_text()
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
#include <stdlib.h>
#include <strings.h>
#include "src/misc/cache/instance/lv_image_cache.h"
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "ui_scroll.h"
#include "terminal_ui.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define EXT_RAM_BSS_ATTR
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""

code+=r"""
#define TITLE "CONSOLE"
#define ICON "unused"
#define FOOTER_HINT "UP/DOWN scroll BACK exit"
#define BODY_X 6
#define BODY_Y (UI_CHROME_HEADER_H+4)
#define TERM_W (ui_screen_w()-12)
#define TERM_H (ui_screen_h()-BODY_Y-UI_CHROME_FOOTER_H-4)
#define SEED_LINES 2
#define STREAM_TIMER_MS 350
static lv_obj_t *s_screen,*s_term;
static lv_timer_t *s_stream;
static bool fail_terminal,fail_timer;
static void push_line(void) {lv_textarea_add_text(s_term,"A log line\n");}
static void stream_cb(lv_timer_t *t) {(void)t;}
static void on_delete(lv_event_t *e) {(void)e;}
static void dev_console_input(void) {}
static void ui_input_set_screen_handler(void (*cb)(void),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *p) {*slot=p;lv_screen_load(p);}
static lv_timer_t *checked_timer(lv_timer_cb_t cb,uint32_t ms,void *p){return fail_timer?NULL:lv_timer_create(cb,ms,p);}
static lv_obj_t *checked_terminal(lv_obj_t *p,lv_coord_t w,lv_coord_t h,lv_align_t a,lv_coord_t x,lv_coord_t y){return fail_terminal?NULL:terminal_ui_create(p,w,h,a,x,y);}
#define lv_timer_create checked_timer
#define terminal_ui_create checked_terminal
"""
for signature in ('static bool build_screen(', 'void ui_dev_console_close('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  assert(build_screen());lv_obj_update_layout(s_screen);
  lv_area_t a;lv_obj_get_coords(s_term,&a);
  assert(a.x1>=0&&a.x2<ui_screen_w()&&a.y1>=UI_CHROME_HEADER_H&&a.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_obj_get_style_opa(s_term,LV_PART_CURSOR)==LV_OPA_TRANSP);
  assert(lv_color_eq(lv_obj_get_style_text_color(s_term,0),current_theme.text_main));
  ui_dev_console_close();ui_dev_console_close();assert(s_stream==NULL);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
  fail_terminal=true;assert(!build_screen()&&s_screen==NULL&&s_term==NULL&&s_stream==NULL);fail_terminal=false;
  fail_timer=true;assert(!build_screen()&&s_screen==NULL&&s_term==NULL&&s_stream==NULL);fail_timer=false;
 }
 puts("PASS: console shared terminal/chrome bounds, themed text, hidden cursor, close and failed terminal/timer allocation; log producer mocked");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/terminal/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/terminal/terminal_ui.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)

# Reuse the same assertions against the C5 console builder and close hook.
old_build=function('static bool build_screen(')
old_close=function('void ui_dev_console_close(')
source=(UI/"screens/settings/c5_console_ui.c").read_text()
code=code.replace(old_build,function('static bool build_screen(')).replace(old_close,function('void ui_c5_console_close('))
code=code.replace('#define TITLE "CONSOLE"','#define TITLE "CONSOLE"\n#define s_drain s_stream\n#define DRAIN_TICK_MS STREAM_TIMER_MS\n#define drain_cb stream_cb\n#define c5_console_input dev_console_input\n#define ui_c5_console_close ui_dev_console_close')
(WORK/"test.c").write_text(NOTICE+code)
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
