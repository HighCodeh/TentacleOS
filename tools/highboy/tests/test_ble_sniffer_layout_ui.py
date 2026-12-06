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

"""Bluetooth sniffer shared scroll layout with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"ble-sniffer-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/bluetooth/ble_sniffer_ui.c").read_text()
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
#define ESP_OK 0
#define ESP_LOGD(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define UI_FB_SELECT 1
#define NOTIFY_WARNING 1
#define SCREEN_BLE_MENU 1
#define SCREEN_BLE_DETECT_MENU 2
#define INPUT_ACTION_PRESS 1
#define INPUT_ACTION_REPEAT 2
#define INPUT_BTN_UP 1
#define INPUT_BTN_DOWN 2
#define INPUT_BTN_BACK 3
typedef struct {int action;int button;} input_event_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
static void notify(int type,const char *text) {(void)type;(void)text;}
static void ui_feedback(int n) {(void)n;}
static void ui_switch_screen(int n) {(void)n;}
static void sniffer_observer(void) {}
static void ble_sniffer_set_observer(void (*cb)(void)) {(void)cb;}
static int starts,stops,deinits,radio_result=1;
static int ble_sniffer_start(void) {starts++;return radio_result;}
static void ble_sniffer_stop(void) {stops++;}
static int bluetooth_service_deinit(void) {deinits++;return 0;}
static const char *esp_err_to_name(int n) {(void)n;return "mock";}
static void feed_tick_cb(lv_timer_t *t) {(void)t;}
static void ble_sniffer_input(const input_event_t *ev,void *ctx);
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen) {*slot=screen;lv_screen_load(screen);}
"""
code+=r"""
static bool fail_timer;
static lv_timer_t *checked_timer(lv_timer_cb_t cb,uint32_t ms,void *p) {return fail_timer?NULL:lv_timer_create(cb,ms,p);}
#define lv_timer_create checked_timer
"""
code+=source[source.index('#define FEED_TICK_MS'):source.index('static void ble_sniffer_input(')]
for signature in ('void ui_ble_sniffer_stop(', 'static void screen_deleted(', 'void ui_ble_sniffer_open(', 'static void render_rows(void) {', 'static void ble_sniffer_input(const input_event_t *ev, void *ctx) {'):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_ble_sniffer_open();assert(!s_has_session&&s_feed_timer==NULL);
  for(int i=0;i<MAX_ROWS;++i) snprintf(s_rows[i],ROW_LEN,"01:23:45:67:89:AB -99 AA BB CC DD EE FF");
  s_row_count=MAX_ROWS;render_rows();lv_obj_update_layout(s_screen);
  lv_area_t area;lv_obj_get_coords(s_hex_panel,&area);
  assert(area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_obj_get_scroll_bottom(s_hex_panel)>0);
  input_event_t down={INPUT_ACTION_PRESS,INPUT_BTN_DOWN};
  for(int i=0;i<30;++i) ble_sniffer_input(&down,NULL);
  assert(lv_obj_get_scroll_y(s_hex_panel)>0&&lv_obj_get_scroll_bottom(s_hex_panel)<=0);
  input_event_t up={INPUT_ACTION_REPEAT,INPUT_BTN_UP};
  for(int i=0;i<30;++i) ble_sniffer_input(&up,NULL);
  assert(lv_obj_get_scroll_y(s_hex_panel)==0);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 int before_starts=starts;
 fail_timer=true;ui_ble_sniffer_open();assert(s_screen==NULL&&starts==before_starts);fail_timer=false;
 radio_result=0;ui_ble_sniffer_open();assert(s_has_session&&s_feed_timer!=NULL);
 int before_stops=stops,before_deinits=deinits;
 ui_ble_sniffer_stop();ui_ble_sniffer_stop();assert(stops==before_stops+1&&deinits==before_deinits+1&&s_feed_timer==NULL);
 lv_obj_delete(s_screen);assert(s_screen==NULL&&stops==before_stops+1);
 ui_ble_sniffer_open();assert(s_has_session);lv_obj_delete(s_screen);assert(!s_has_session&&s_feed_timer==NULL);
 puts("PASS: Sniffer shared scroll reaches all seven wrapped rows in both orientations/themes; radio mocked; timer failure, failed start and idempotent close/delete");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
