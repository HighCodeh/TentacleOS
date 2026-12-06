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

"""Exercise the production date editor in both orientations and themes."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "time-settings"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/settings/time_settings_ui.c").read_text()
NOTICE = source.split("#include", 1)[0]
(WORK / "esp_err.h").write_text(NOTICE + "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n")
(WORK / "esp_log.h").write_text(NOTICE + "#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
def function(signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"

code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "control_skin_ui.h"
ui_theme_t current_theme;
static time_t sys_time_now(void) {return 1709164800;}
static void time_input(void) {}
static void ui_input_set_screen_handler(void (*fn)(void), void *ctx) {(void)fn;(void)ctx;}
static void ui_screen_load_owned(lv_obj_t **owner, lv_obj_t *screen) {*owner=screen;lv_screen_load(screen);}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
"""
code += source[source.index("#define TIME_ICON"):source.index("static void str_upper")]
for signature in ("static void str_upper(", "static int days_in_month(", "static void clamp_day(",
                  "static void field_adjust(", "static void update_display(", "static lv_obj_t *make_field(",
                  "static void make_sep(", "static lv_obj_t *make_row(", "void ui_time_open("):
    code += function(signature)
code += r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void contained(lv_obj_t *o,lv_obj_t *p) {
 lv_area_t a,b;lv_obj_get_coords(o,&a);lv_obj_get_coords(p,&b);
 assert(a.x1>=b.x1 && a.x2<=b.x2 && a.y1>=b.y1 && a.y2<=b.y2);
 for(unsigned i=0;i<lv_obj_get_child_count(o);++i) contained(lv_obj_get_child(o,i),o);
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_time_open();lv_obj_update_layout(s_screen);
  lv_obj_t *card=lv_obj_get_child(s_screen,2);contained(card,s_screen);
  assert(lv_obj_get_y(card)>=UI_CHROME_HEADER_H);
  assert(lv_obj_get_y(card)+lv_obj_get_height(card)<=ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_color_eq(lv_obj_get_style_text_color(s_wkday,0),current_theme.text_secondary));
  for(int field=0;field<FIELD_COUNT;++field) {s_focus=field;field_adjust(1);update_display();lv_obj_update_layout(s_screen);contained(card,s_screen);}
  s_tm=(struct tm){.tm_year=124,.tm_mon=1,.tm_mday=29};s_focus=FIELD_YEAR;field_adjust(1);assert(s_tm.tm_mday==28);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 puts("PASS: date editor fields, leap date, theme text and chrome bounds in both orientations");
}
"""
test = WORK / "test.c"
test.write_text(NOTICE + code)
command = ["cc", "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE"]
for folder in (WORK, BASE, UI / "include", UI / "components/button/include", UI / "components/chrome/include", ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(test), str(UI / "components/button/control_skin_ui.c"), str(UI / "components/button/control_glyphs.c"), str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], check=True, timeout=30)
