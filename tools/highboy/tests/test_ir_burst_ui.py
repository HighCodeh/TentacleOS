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

"""IR burst presentation and shutdown; transmission is mocked."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"ir-burst"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/infrared/ir_burst_ui.c").read_text()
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
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "sigwave_ui.h"
#include "esp_log.h"
ui_theme_t current_theme;
static const char *TAG="TEST";
#define EXT_RAM_BSS_ATTR
#define IR_STORE_MAX_ENTRIES 10
#define NOTIFY_WARNING 1
#define SCREEN_IR_MENU 1
typedef struct {char path[64],name[32];} ir_store_entry_t;
typedef struct {int ignored;} input_event_t;
static int entries=3,errors;
static bool fail_timer;
static int ir_store_list(ir_store_entry_t *e,int count) {(void)e;(void)count;return entries;}
static void ir_burst_input(const input_event_t *e,void *c) {(void)e;(void)c;}
static void burst_tick_cb(lv_timer_t *t) {(void)t;}
static void ui_input_set_screen_handler(void (*f)(const input_event_t *,void *),void *ctx) {(void)f;(void)ctx;}
static void ui_switch_screen(int screen) {(void)screen;}
static void notify(int type,const char *text) {(void)type;(void)text;++errors;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *root) {(void)owner;lv_screen_load(root);}
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
"""
code+=source[source.index('#define IR_BURST_ICON'):source.index('static void ir_burst_input(')]
for signature in ('void ui_ir_burst_close(', 'static void screen_deleted(', 'void ui_ir_burst_open('):code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) for(int empty=0;empty<2;++empty) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  entries=empty?0:3;ui_ir_burst_open();assert(s_screen);
  lv_label_set_text(s_log_label,"A very long filename for a saved infrared capture.ir");
  lv_obj_update_layout(s_screen);
  lv_obj_t *objects[]={s_status_label,s_count_label,s_bar,s_card,s_log_label};
  for(unsigned i=0;i<5;++i) {
   lv_area_t area;lv_obj_get_coords(objects[i],&area);
   assert(area.x1>=0&&area.x2<ui_screen_w());
   assert(area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
   if(i) {lv_area_t prev;lv_obj_get_coords(objects[i-1],&prev);assert(area.y1>prev.y2);}
  }
  lv_area_t card,wave;lv_obj_get_coords(s_card,&card);lv_obj_get_coords(s_sig,&wave);
  assert(wave.x1>=card.x1&&wave.x2<=card.x2&&wave.y1>=card.y1&&wave.y2<=card.y2);
  ui_ir_burst_close();ui_ir_burst_close();assert(!s_burst_timer);
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);assert(!s_screen&&!s_card);
 }
 fail_timer=true;entries=3;ui_ir_burst_open();assert(!s_screen&&!s_burst_timer&&errors==1);
 puts("PASS: IR burst content bounds, long filename, empty state, themes/orientations, close and timer failure");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/sigwave/sigwave_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
