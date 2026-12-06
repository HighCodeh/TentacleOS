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

"""Exercise Bluetooth keyboard layout and lifecycle with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "ble-keyboard"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/bluetooth/ble_keyboard_ui.c").read_text()
NOTICE = source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE + "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n")
(WORK / "esp_log.h").write_text(NOTICE + "#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
(WORK / "assets_manager.h").write_text(NOTICE + '#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p) {(void)p;return NULL;}\n')
def function(signature):
    start=source.index(signature); end=source.index("{",start)+1; depth=1
    while depth:
        depth += (source[end]=="{")-(source[end]=="}");end+=1
    return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "control_skin_ui.h"
#include "waves_ui.h"
#include "esp_log.h"
ui_theme_t current_theme;
static const char *TAG="TEST";
static bool fail_timer;
static int failures;
static void cursor_timer_cb(lv_timer_t *timer) {(void)timer;}
static void allocation_failed(void) {++failures;}
static void ble_hid_deinit(void) {}
static void ui_feedback(int event) {(void)event;}
static void notify(int event,const char *text) {(void)event;(void)text;}
#define UI_FB_READ 1
#define NOTIFY_INFO 1
void ui_chrome_footer_set_text(lv_obj_t *footer,const char *text) {(void)footer;(void)text;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
"""
code+=source[source.index("#define CONN_POLL_MS"):source.index("static void keyboard_input(")]
for signature in ("static void fade_in(","static lv_obj_t *make_body(","static bool build_pairing(","static void update_terminal(","static void build_console(void) {", "void ui_ble_keyboard_stop("):
 code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(s_screen,0,0);lv_obj_set_style_border_width(s_screen,0,0);lv_screen_load(s_screen);
  s_body=make_body(s_screen);assert(s_body&&build_pairing());lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<lv_obj_get_child_count(s_body);++i) {
   lv_area_t area;lv_obj_get_coords(lv_obj_get_child(s_body,i),&area);
   assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  }
  build_console();assert(s_connected&&s_cursor_timer&&s_term_label);lv_obj_update_layout(s_screen);
  lv_area_t area;lv_obj_get_coords(lv_obj_get_parent(s_term_label),&area);
  assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  memset(s_typed,'W',sizeof(s_typed)-1);s_typed[sizeof(s_typed)-1]=0;update_terminal();
  assert(lv_obj_get_scroll_y(lv_obj_get_parent(s_term_label))>=0);
  ui_ble_keyboard_stop();ui_ble_keyboard_stop();assert(!s_cursor_timer&&!s_connected);
  fail_timer=true;int before=failures;build_console();assert(failures==before+1&&!s_connected);fail_timer=false;
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: keyboard pairing/console content bounds, themes/orientations, timer failure and close");
}
"""
test=WORK/"test.c";test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/button/include",UI/"components/waves/include",UI/"components/chrome/include",UI/"components/file_icon/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I"+str(folder)]
command += [str(test)]
for component in ("list/ui_list.c","scroll/ui_scroll.c","file_icon/file_icon_ui.c","button/control_skin_ui.c","button/control_glyphs.c","waves/waves_ui.c"):
    command += [str(UI/"components"/component)]
command += [str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
