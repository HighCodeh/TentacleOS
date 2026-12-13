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

"""Exercise GPIO row geometry, selection and header ownership with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "gpio-ui"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/gpio/gpio_ui.c").read_text()
NOTICE = source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE + '#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\nstatic inline const char *esp_err_to_name(int e) {(void)e;return "test";}\n')
(WORK / "esp_log.h").write_text(NOTICE + "#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n")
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
#include "gpio_header.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "control_skin_ui.h"
#include "esp_log.h"
static const char *TAG="TEST";
static int allocation_count, fail_at;
static lv_obj_t *test_obj_create(lv_obj_t *parent) {return ++allocation_count==fail_at?NULL:lv_obj_create(parent);}
static lv_obj_t *test_label_create(lv_obj_t *parent) {return ++allocation_count==fail_at?NULL:lv_label_create(parent);}
#define lv_obj_create test_obj_create
#define lv_label_create test_label_create
ui_theme_t current_theme;
static gpio_hdr_info_t pins[GPIO_HEADER_COUNT];
static gpio_hdr_mode_t modes[GPIO_HEADER_COUNT];
static int begin_count,restore_count;
static bool header_busy;
static int menu_count,notice_count;
esp_err_t gpio_header_begin(void) {if(header_busy)return 1;begin_count++;return ESP_OK;}
esp_err_t gpio_header_restore_all(void) {restore_count++;return ESP_OK;}
int gpio_header_count(void) {return GPIO_HEADER_COUNT;}
const gpio_hdr_info_t *gpio_header_info(int i) {return &pins[i];}
bool gpio_header_is_actionable(int i) {return i>=0 && i<GPIO_HEADER_COUNT && i%3!=0;}
gpio_hdr_mode_t gpio_header_mode(int i) {return modes[i];}
bool gpio_header_level(int i) {(void)i;return true;}
int gpio_header_read(int i) {return i%2;}
uint8_t gpio_header_pwm_get(int i) {(void)i;return 100;}
static void gpio_input(void) {}
static void ui_input_set_screen_handler(void (*fn)(void),void *ctx) {(void)fn;(void)ctx;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *screen) {*owner=screen;lv_screen_load(screen);}
#define SCREEN_MENU 0
#define NOTIFY_WARNING 0
static void ui_switch_screen(int screen) {assert(header_busy && screen==SCREEN_MENU);menu_count++;}
static void notify(int kind,const char *text) {(void)kind;assert(header_busy && strstr(text,"busy"));notice_count++;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *text,const char *icon) {(void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {(void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
"""
code+=source[source.index("#define HDR_ICON"):source.index("static const char *mode_short")]
for signature in ("static const char *mode_short(","static lv_obj_t *make_chip(","static void set_chip(","static void hide_chip(","static void set_pill(","static void hide_pill(","static void update_row(","static void apply_selection(","static bool make_row(","static bool build_list(","static void poll_live(","static void poll_cb(","void ui_gpio_close(","static void on_delete(","void ui_gpio_open("):
    code+=function(signature)
code+=r"""
#undef lv_obj_create
#undef lv_label_create
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void check_children(lv_obj_t *parent) {
 lv_area_t b;lv_obj_get_coords(parent,&b);
 for(unsigned i=0;i<lv_obj_get_child_count(parent);++i) {
  lv_obj_t *o=lv_obj_get_child(parent,i);if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))continue;
  lv_area_t a;lv_obj_get_coords(o,&a);
  if(a.x1<b.x1||a.x2>b.x2||a.y1<b.y1||a.y2>b.y2) fprintf(stderr,"child %d,%d..%d,%d parent %d,%d..%d,%d\n",a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
  assert(a.x1>=b.x1 && a.x2<=b.x2 && a.y1>=b.y1 && a.y2<=b.y2);
  check_children(o);
 }
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int i=0;i<GPIO_HEADER_COUNT;++i) {
  pins[i]=(gpio_hdr_info_t){.pin=i+1,.klass=i%3==0?GPIO_HDR_LOCKED:GPIO_HDR_FREE,.label="Very long GPIO description",.func="Long function description"};
  modes[i]=i%4;
 }
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_gpio_open();lv_obj_update_layout(s_screen);
  assert(s_row_count==GPIO_HEADER_COUNT && s_is_header_owned && s_poll);
  assert(lv_obj_get_y(s_list)==UI_CHROME_HEADER_H);
  assert(lv_obj_get_y(s_list)+lv_obj_get_height(s_list)<=ui_screen_h()-UI_CHROME_FOOTER_H);
  for(int i=0;i<s_row_count;++i) check_children(s_rows[i].row);
  int count=s_row_count; s_row_count=0;
  unsigned children=lv_obj_get_child_count(s_list);
  for(int failure=1;failure<=8;++failure) {
   allocation_count=0;fail_at=failure;
   assert(!make_row(0));assert(s_row_count==0);
   assert(lv_obj_get_child_count(s_list)==children);
  }
  fail_at=0;s_row_count=count;
  s_sel=GPIO_HEADER_COUNT-1;apply_selection();lv_obj_update_layout(s_screen);
  ui_gpio_close();ui_gpio_close();assert(!s_is_header_owned && !s_poll);assert(restore_count==begin_count);
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);
  assert(s_screen==NULL && s_row_count==0 && restore_count==begin_count);
 }
 ui_gpio_open();lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);
 assert(!s_poll && !s_is_header_owned && restore_count==begin_count);
 header_busy=true;ui_gpio_open();assert(!s_is_header_owned && !s_poll && !s_screen);
 assert(menu_count==1 && notice_count==1 && restore_count==begin_count);
 puts("PASS: GPIO modes, long labels, shared layout, orientations/themes and idempotent header release");
}
"""
test=WORK/"test.c";test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/button/include",UI/"components/chrome/include",UI/"components/file_icon/include",ROOT/"firmware_p4/components/Drivers/gpio_header/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I"+str(folder)]
command += [str(test)]
for component in ("list/ui_list.c","scroll/ui_scroll.c","file_icon/file_icon_ui.c","button/control_skin_ui.c","button/control_glyphs.c"):
    command += [str(UI/"components"/component)]
command += [str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
