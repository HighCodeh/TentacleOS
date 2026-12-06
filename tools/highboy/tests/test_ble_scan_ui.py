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

"""Exercise Bluetooth scan layout and lifecycle with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "ble-scan"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/bluetooth/ble_scan_ui.c").read_text()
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
static void ui_feedback(int event) {(void)event;}
#define UI_FB_NAV 1
lv_obj_t *ui_chrome_header(lv_obj_t *root,const char *title,const char *icon) {(void)root;(void)title;(void)icon;return NULL;}
lv_obj_t *ui_chrome_footer(lv_obj_t *root,const char *text) {(void)root;(void)text;return NULL;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
#include "assets_manager.h"
"""
code+=source[source.index("#define STATUS_TICK_MS"):source.index("static void scan_status_tick_cb(")]
for signature in ("static uint32_t blip_hex(","static int rssi_to_radius(","static lv_obj_t *radar_ring(","static lv_obj_t *radar_dot(","static bool radar_axis(","static bool build_scan_hero(","static bool build_empty_hero(","static void update_selection(","static bool build_radar(","static bool build_results(","void ui_ble_scan_close("):
 code+=function(signature)
code+=r"""
static void tick(lv_timer_t *timer) {(void)timer;}
static void check_bounds(lv_obj_t *object) {
 lv_area_t area;lv_obj_get_coords(object,&area);
 assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(s_screen,0,0);lv_obj_set_style_border_width(s_screen,0,0);lv_screen_load(s_screen);
  assert(build_scan_hero());lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<lv_obj_get_child_count(s_screen);++i)check_bounds(lv_obj_get_child(s_screen,i));
  lv_obj_clean(s_screen);s_scan_state=SCAN_DONE;s_dev_count=0;
  assert(build_results());lv_obj_update_layout(s_screen);check_bounds(lv_obj_get_child(s_screen,0));
  lv_obj_clean(s_screen);s_dev_count=BLE_MAX_DEVS;
  for(int i=0;i<s_dev_count;++i){snprintf(s_devs[i].name,sizeof(s_devs[i].name),"%.23s","Very long Bluetooth name");snprintf(s_devs[i].vendor,sizeof(s_devs[i].vendor),"Very long vendor name");s_devs[i].rssi=-40-i*5;}
  assert(build_results());lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<lv_obj_get_child_count(s_screen);++i)check_bounds(lv_obj_get_child(s_screen,i));
  for(int i=0;i<s_dev_count;++i){s_sel=i;update_selection();lv_obj_update_layout(s_screen);check_bounds(s_chip_name);check_bounds(s_chip_meta);check_bounds(s_chip_rssi);assert(lv_obj_get_x(s_chip_name)+lv_obj_get_width(s_chip_name)<=lv_obj_get_x(s_chip_rssi));}
  s_status_timer=lv_timer_create(tick,50,NULL);assert(s_status_timer);ui_ble_scan_close();ui_ble_scan_close();assert(!s_status_timer);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: BLE search/empty/radar bounds, long labels, themes/orientations and timer close");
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
