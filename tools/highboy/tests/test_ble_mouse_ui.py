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

"""Exercise BLE mouse presentation and allocation cleanup with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "ble-mouse"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/bluetooth/ble_mouse_ui.c").read_text()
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
#include <stdint.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_semantic.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "control_skin_ui.h"
#include "esp_log.h"
#include "waves_ui.h"
#define ESP_OK 0
ui_theme_t current_theme;
static const char *TAG="TEST";
static bool fail_timer;
static bool fail_hid;
static int hid_starts;
static int ble_hid_init(void) {++hid_starts;return fail_hid?1:0;}
static void pair_timer_cb(lv_timer_t *timer) {(void)timer;}
static int errors,stops;
static int64_t esp_timer_get_time(void) {return 1;}
static void mouse_timer_cb(lv_timer_t *timer) {(void)timer;}
static void blink_loop(lv_obj_t *o,int a,int b,int c) {(void)o;(void)a;(void)b;(void)c;}
static void handle_input(void) {}
static void ui_input_set_screen_handler(void (*f)(void),void *ctx) {(void)f;(void)ctx;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *root) {(void)owner;lv_screen_load(root);}
static void ble_hid_deinit(void) {++stops;}
static void ui_switch_screen(int screen) {(void)screen;}
static void notify(int type,const char *text) {(void)type;(void)text;++errors;}
#define SCREEN_BLE_MENU 1
#define NOTIFY_WARNING 1
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
"""
code+=source[source.index("#define NAV_TIMER_INTERVAL_MS"):source.index("static void opa_cb")]
code+=source[source.index("enum { PAIR_WAIT"):source.index("static lv_obj_t *pair_waves(")]
code+=source[source.index("typedef struct {"):source.index("static void mouse_apply_focus(")]
for signature in ("static void mouse_apply_focus(","static lv_obj_t *mouse_make_button(","void ui_ble_mouse_stop(","void ui_ble_mouse_open(","static lv_obj_t *pair_waves(","void ui_ble_mouse_pairing_open("):
 code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_ble_mouse_pairing_open();assert(s_pair_screen&&s_pair_timer);
  lv_obj_update_layout(s_pair_screen);
  lv_area_t wave,status;lv_obj_get_coords(s_pair_waves,&wave);lv_obj_get_coords(s_pair_status,&status);
  assert(wave.y1>=UI_CHROME_HEADER_H&&wave.y2<status.y1&&status.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  ui_ble_mouse_stop();
  ui_ble_mouse_open();assert(s_mouse_screen&&s_mouse_timer);
  lv_obj_update_layout(s_mouse_screen);
  for(int i=0;i<M_COUNT;++i) {
   mouse_apply_focus(s_mouse_objs[i],true);lv_obj_t *label=lv_obj_get_child(s_mouse_objs[i],0);
   lv_label_set_text(label,"A very long mouse action name");lv_obj_update_layout(s_mouse_screen);
   lv_area_t area,text;lv_obj_get_coords(s_mouse_objs[i],&area);lv_obj_get_coords(label,&text);
   assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
   assert(text.x1>=area.x1&&text.x2<=area.x2&&text.y1>=area.y1&&text.y2<=area.y2);
  }
  ui_ble_mouse_stop();assert(!s_mouse_timer);
 }
 fail_timer=true;ui_ble_mouse_open();assert(!s_mouse_screen&&!s_mouse_timer&&errors==1);
 int starts=hid_starts;ui_ble_mouse_pairing_open();assert(!s_pair_screen&&!s_pair_timer&&hid_starts==starts&&errors==2);
 fail_timer=false;fail_hid=true;ui_ble_mouse_pairing_open();assert(s_pair_screen&&!s_pair_timer&&errors==3);
 ui_ble_mouse_stop();
 puts("PASS: mouse shared controls, theme/orientation bounds, long labels and timer allocation cleanup");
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
