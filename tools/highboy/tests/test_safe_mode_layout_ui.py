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

"""Recovery messages preserve confirmation and shared chrome bounds."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"safe-mode-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/safe_mode/safe_mode_ui.c").read_text()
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
#define TITLE_ICON "icon"
#define MESSAGE_SIDE_PAD 16
#define MESSAGE_BORDER 2
#define FACTORY_TASK_STACK 8192
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define NOTIFY_WARNING 1
typedef int sm_action_t;
enum {ACTION_RESET_ALL, ACTION_RESET_CONFIG};
enum {SM_ERROR,SM_WORKING};
static int s_state, starts, notices;
static lv_obj_t *s_screen;
static bool fail_screen;
static void safe_mode_input(void) {}
static void factory_task(void *p) {(void)p;}
static void show_reset_error(void) {s_state=SM_ERROR;}
static void ui_input_set_screen_handler(void (*cb)(void),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen) {*slot=screen;lv_screen_load(screen);}
static void notify(int type,const char *text) {(void)type;(void)text;++notices;}
static int xTaskCreatePinnedToCore(void (*cb)(void *),const char *name,int stack,void *arg,int prio,void *handle,int core) {(void)cb;(void)name;(void)stack;(void)arg;(void)prio;(void)handle;(void)core;++starts;return pdPASS;}
static lv_obj_t *screen_create(void) {return fail_screen?NULL:ui_chrome_screen_create();}
#define ui_chrome_screen_create screen_create
"""
code+=function('static bool\nbuild_message(')
code+=function('static void start_reset(')
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=screen_create();lv_screen_load(s_screen);
  assert(build_message("RESET CONFIG","Restore all settings to factory defaults?\nUser data is kept.","OK confirm BACK cancel",current_theme.border_accent));
  lv_obj_update_layout(s_screen);
  lv_area_t text;lv_obj_get_coords(lv_obj_get_child(s_screen,2),&text);
  assert(text.x1>=0&&text.x2<ui_screen_w());assert(text.y1>=UI_CHROME_HEADER_H&&text.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  lv_obj_t *previous=s_screen;unsigned previous_starts=starts;fail_screen=true;
  start_reset(ACTION_RESET_ALL);assert(s_screen==previous&&lv_screen_active()==previous&&starts==previous_starts&&s_state==SM_ERROR);
  fail_screen=false;start_reset(ACTION_RESET_CONFIG);assert(starts==previous_starts+1);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 assert(notices==4);
 puts("PASS: recovery shared chrome, confirmation bounds, failed screen preserves previous view and prevents reset worker");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
