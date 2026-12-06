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

"""Wardrive shared chrome and landscape dashboard lifetime."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"wardrive-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/wifi/wardrive_ui.c").read_text()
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
#include "ui_semantic.h"
#include "esp_log.h"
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

code+=r"""
#define ESP_LOGE(tag,...) ((void)(tag))
#define NOTIFY_WARNING 1
#define SCREEN_WIFI_MENU 1
#include "wardrive.h"
#define ESP_OK 0
static const char *esp_err_to_name(int e) {(void)e;return "error";}
typedef struct {int button,action;} input_event_t;
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT};
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT};
void wardrive_get_status(wardrive_status_t *s) {*s=(wardrive_status_t){0};}
void wardrive_pause(bool p) {(void)p;}
int wardrive_start(uint8_t b) {(void)b;return 0;}
static bool fail_timer;
static int exits;
static bool lvgl_glue_is_landscape(void) {return ui_screen_w()>ui_screen_h();}
static void lvgl_glue_toggle_rotation(void) {int w=ui_screen_w(),h=ui_screen_h();lv_display_set_resolution(NULL,h,w);}
static void notify(int n,const char *s) {(void)n;(void)s;}
void wardrive_stop(void) {}
static void ui_switch_screen(int n) {(void)n;++exits;}
static void input(const input_event_t *,void *);
static void refresh(lv_timer_t *t) {(void)t;}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen) {*slot=screen;lv_screen_load(screen);}
static lv_timer_t *timer_create(lv_timer_cb_t cb,uint32_t period,void *p) {return fail_timer?NULL:lv_timer_create(cb,period,p);}
#define lv_timer_create timer_create
void wardrive_ui_stop(void);
"""
code+=source[source.index('#define WARD_UI_REFRESH_MS'):source.index('static void refresh(')].replace('static const char *TAG = "WARD_UI";','')
for signature in ('static lv_obj_t *label(', 'static lv_obj_t *panel(', 'static void screen_deleted(', 'void wardrive_ui_open(', 'void wardrive_ui_stop(', 'static void input(const input_event_t *ev, void *ctx) {'):code+=function(signature)
code+=r"""
static void dispose(void) {lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_screen&&!s_timer);}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  wardrive_ui_open();assert(s_timer&&ui_screen_w()==320);lv_obj_update_layout(s_screen);
  lv_obj_t *labels[]={s_badge,s_metric[0],s_metric[1],s_metric[2],s_rows[0],s_rows[1],s_rows[2],s_rows[3],s_gps,s_position,s_card};
  lv_label_set_text(s_position,"12.12345\n-123.12345\nHDOP 1.2\n30.0 km/h");lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<sizeof(labels)/sizeof(labels[0]);++i) {lv_area_t a;lv_obj_get_coords(labels[i],&a);if(!(a.y1>=UI_CHROME_HEADER_H&&a.y2<ui_screen_h()-UI_CHROME_FOOTER_H&&a.x1>=0&&a.x2<ui_screen_w())) fprintf(stderr,"label %u: %d %d %d %d screen %d %d\n",i,a.x1,a.y1,a.x2,a.y2,ui_screen_w(),ui_screen_h());assert(a.y1>=UI_CHROME_HEADER_H&&a.y2<ui_screen_h()-UI_CHROME_FOOTER_H&&a.x1>=0&&a.x2<ui_screen_w());}
  lv_area_t position,card;lv_obj_get_coords(s_position,&position);lv_obj_get_coords(s_card,&card);assert(position.y2<card.y1);
  s_details=true;lv_obj_remove_flag(s_diag_panel,LV_OBJ_FLAG_HIDDEN);lv_label_set_text(s_diag,"Long diagnostics\nline two\nline three\nline four\nline five\nline six\nline seven\nline eight\nline nine\nline ten");lv_obj_update_layout(s_screen);
  for(int i=0;i<8;++i)input(&(input_event_t){INPUT_BTN_DOWN,INPUT_ACTION_PRESS},NULL);
  lv_obj_update_layout(s_screen);assert(lv_obj_get_scroll_y(s_diag_panel)>0);
  wardrive_ui_stop();assert(!s_timer&&lvgl_glue_is_landscape()==(bool)wide);dispose();assert(lvgl_glue_is_landscape()==(bool)wide);
  fail_timer=true;int before=exits;wardrive_ui_open();assert(!s_screen&&!s_timer&&exits==before+1&&lvgl_glue_is_landscape()==(bool)wide);fail_timer=false;
 }
 puts("PASS: Wardrive shared chrome/card, dashboard bounds, GPS text, theme, landscape ownership/restoration and timer failure");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl",ROOT/"firmware_p4/components/Service/wardrive/include"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
