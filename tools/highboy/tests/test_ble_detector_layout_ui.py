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

"""Bluetooth detector result lists and shared scrolling with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"ble-detector-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/bluetooth/ble_tracker_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
(WORK/"esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
(WORK/"assets_manager.h").write_text(NOTICE+'#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p) {(void)p;return NULL;}\n')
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
#include "ui_scroll.h"
#include "ui_list.h"
#include "waves_ui.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define MESHCORE_NAME_MAX 40
#define EXT_RAM_BSS_ATTR
typedef int lora_proto_t;
#define LORA_PROTO_NONE 0
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""

for kind in ("tracker", "skimmer"):
 source=(UI/f"screens/bluetooth/ble_{kind}_ui.c").read_text()
 test=code+r"""
#include <string.h>
#define UI_FB_READ 1
#define NOTIFY_WARNING 1
#define SCREEN_BLE_DETECT_MENU 1
#define POLL_MS 800
typedef struct {int button,action;} input_event_t;
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN};
enum {INPUT_ACTION_PRESS,INPUT_ACTION_RELEASE,INPUT_ACTION_REPEAT};
static void ui_feedback(int n) {(void)n;}
static void notify(int n,const char *s) {(void)n;(void)s;}
static void ui_switch_screen(int n) {(void)n;}
typedef struct {char name[32],type_str[32];uint8_t addr[6];int8_t rssi;} record_t;
typedef record_t tracker_detector_record_t;
typedef record_t skimmer_detector_record_t;
static record_t records[3];
static record_t *tracker_detector_get_results(uint16_t *n) {*n=3;return records;}
static record_t *skimmer_detector_get_results(uint16_t *n) {*n=3;return records;}
static lv_obj_t *s_screen,*s_body,*s_banner;
"""
 test+='\n'.join(line for line in source.splitlines() if line.startswith('#define') and not line.startswith('#define POLL_MS'))+'\n'
 if kind=="tracker":test+=function('static void clear_screen_children(')
 test+=function('static bool make_tracker_card(' if kind=="tracker" else 'static bool make_suspect_card(')
 test+=function('static void build_results_view(void) {')
 test+=function(f'static void ble_{kind}_input(const input_event_t *ev, void *ctx) {{')
 test+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  for(int i=0;i<3;++i) {strcpy(records[i].name,"Long Bluetooth device name");strcpy(records[i].type_str,"Long Bluetooth tracker name");records[i].rssi=-60;}
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);build_results_view();assert(s_body);lv_obj_update_layout(s_screen);
  lv_area_t area;lv_obj_get_coords(s_body,&area);assert(area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_obj_get_child_count(s_body)==4);
  for(unsigned i=0;i<4;++i) {lv_obj_t *row=lv_obj_get_child(s_body,i);lv_area_t a;lv_obj_get_coords(row,&a);assert(a.x1>=0&&a.x2<ui_screen_w());}
"""
 test+=f'  for(int i=0;i<12;++i) ble_{kind}_input(&(input_event_t){{INPUT_BTN_DOWN,INPUT_ACTION_PRESS}},NULL);\n'
 test+=r"""
  lv_obj_update_layout(s_screen);lv_area_t last;lv_obj_get_coords(lv_obj_get_child(s_body,3),&last);assert(last.y2<=area.y2);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: Bluetooth detector shared rows, bounded scrolling, long names, both orientations and themes");
}
"""
 (WORK/"test.c").write_text(NOTICE+test)
 command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
 for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/file_icon/include",UI/"components/waves/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
 command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/list/ui_list.c"),str(UI/"components/file_icon/file_icon_ui.c"),str(UI/"components/waves/waves_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
 subprocess.run(command,check=True,timeout=60)
 subprocess.run([str(WORK/"test")],check=True,timeout=30)
