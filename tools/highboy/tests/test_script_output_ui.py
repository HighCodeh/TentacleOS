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

"""Script output shared chrome and scroll layout with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"script-output-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/dev/scripts_ui.c").read_text()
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
#include "ui_list.h"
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
#define SCRIPT_STATUS_LINES 2
#define SCRIPT_ICON "unused"
#define ESP_OK 0
#define ESP_LOGW(...) ((void)0)
#define NOTIFY_WARNING 1
#define SCREEN_DEV_MENU 1
#define INPUT_ACTION_PRESS 1
#define INPUT_ACTION_REPEAT 2
#define INPUT_BTN_UP 1
#define INPUT_BTN_DOWN 2
#define INPUT_BTN_BACK 3
#define INPUT_BTN_OK 4
typedef struct {int action,button;} input_event_t;
typedef struct {int selected;} menu_component_t;
static menu_component_t s_menu;
static lv_obj_t *s_screen,*s_output,*s_status,*s_output_panel;
static bool s_is_output_view;
static size_t s_count=1;
static char s_files[1][16]={"test.lua"};
static struct {bool is_running;} s_snapshot;
static int starts,stops,lists;
static bool fail_header, has_display, has_context, modal_open;
static lv_timer_t *s_timer;
static uint32_t s_consent_generation;
static bool script_runner_has_display(void) {return has_display;}
static void *tos_app_ctx_current(void) {return has_context?&s_timer:NULL;}
static bool msgbox_is_open(void) {return modal_open;}
static void msgbox_close(void) {modal_open=false;}
static void timer_cb(lv_timer_t *t) {(void)t;}
static void notify(int type,const char *text) {(void)type;(void)text;}
static void build_list(void) {lists++;s_is_output_view=false;}
static void script_runner_stop(void) {stops++;}
static void script_runner_snapshot(void *p) {(void)p;}
static esp_err_t script_runner_start(const char *p) {(void)p;assert(s_output&&s_status&&s_is_output_view);starts++;return 0;}
static const char *esp_err_to_name(int n) {(void)n;return "test";}
static void refresh_output(lv_timer_t *t) {(void)t;}
static void ui_switch_screen(int n) {(void)n;}
static void menu_component_next(menu_component_t *p) {(void)p;}
static void menu_component_prev(menu_component_t *p) {(void)p;}
static int menu_component_get_selected(menu_component_t *p) {return p->selected;}
static lv_obj_t *checked_header(lv_obj_t *p,const char *t,const char *i) {return fail_header?NULL:ui_chrome_header(p,t,i);}
#define ui_chrome_header checked_header
"""
for signature in ('static bool show_output(', 'static void scripts_input(', 'void ui_scripts_stop('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);
  input_event_t ok={INPUT_ACTION_PRESS,INPUT_BTN_OK};
  s_is_output_view=false;int previous=starts;s_menu.selected=0;s_count=1;s_snapshot.is_running=true;
  scripts_input(&ok,NULL);assert(starts==previous+1&&s_is_output_view);
  lv_label_set_text(s_status,"A long status describing the current execution result and operation");
  lv_label_set_text(s_output,"line 1\nline 2\nline 3\nline 4\nline 5\nline 6\nline 7\nline 8\nline 9\nline 10\nline 11\nline 12\nline 13\nline 14\nline 15\nline 16\nline 17\nline 18\nline 19\nline 20");
  lv_obj_update_layout(s_screen);
  lv_area_t status,panel;lv_obj_get_coords(s_status,&status);lv_obj_get_coords(s_output_panel,&panel);
  assert(status.y1>=UI_CHROME_HEADER_H&&status.y2<panel.y1&&panel.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(panel.x1>=0&&panel.x2<ui_screen_w());
  input_event_t down={INPUT_ACTION_REPEAT,INPUT_BTN_DOWN},up={INPUT_ACTION_PRESS,INPUT_BTN_UP};
  for(int i=0;i<40;++i)scripts_input(&down,NULL);
  assert(lv_obj_get_scroll_y(s_output_panel)>0&&lv_obj_get_scroll_bottom(s_output_panel)<=0);
  for(int i=0;i<40;++i)scripts_input(&up,NULL);
  assert(lv_obj_get_scroll_y(s_output_panel)==0);
  int stopped=stops;scripts_input(&ok,NULL);assert(stops==stopped+1);
  input_event_t back={INPUT_ACTION_PRESS,INPUT_BTN_BACK};scripts_input(&back,NULL);assert(!s_is_output_view);
  previous=starts;fail_header=true;scripts_input(&ok,NULL);assert(starts==previous&&!s_is_output_view&&s_output==NULL);fail_header=false;
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 has_display=has_context=true;s_timer=lv_timer_create(timer_cb,100,NULL);
 int before_stops=stops;ui_scripts_stop();assert(s_timer==NULL&&stops==before_stops);
 has_display=false;s_timer=lv_timer_create(timer_cb,100,NULL);s_consent_generation=1;modal_open=true;
 ui_scripts_stop();assert(s_timer==NULL&&stops==before_stops+1&&!modal_open&&s_consent_generation==0);
 puts("PASS: script output chrome, status/scroll bounds, themes/orientations, directional input and failed UI prevents execution; engine mocked; close releases timer and preserves owned script display");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/file_icon/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/list/ui_list.c"),str(UI/"components/file_icon/file_icon_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
