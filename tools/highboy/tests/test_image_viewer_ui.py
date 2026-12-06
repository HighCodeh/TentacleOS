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

"""Image viewer chrome, navigation, fitting and media lifetime."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"image-viewer"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/images/image_viewer_ui.c").read_text()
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
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define NOTIFY_WARNING 1
#define UI_FB_NAV 0
#define SCREEN_FILES 1
typedef int screen_id_t;
static bool fail_timer;
static unsigned notices;
static void notify(int type,const char *text) {(void)type;(void)text;++notices;}
static void ui_feedback(int n) {(void)n;}
static void ui_switch_screen(int n) {(void)n;}
static void image_viewer_input(void) {}
static void ui_input_set_screen_handler(void (*cb)(void),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen) {*slot=screen;lv_screen_load(screen);}
void ui_chrome_footer_set_text(lv_obj_t *footer,const char *text) {(void)footer;(void)text;}
static uint8_t *read_file(const char *path,size_t *length) {(void)path;*length=0;return NULL;}
static lv_timer_t *timer_create(lv_timer_cb_t cb,uint32_t period,void *p) {return fail_timer?NULL:lv_timer_create(cb,period,p);}
#define lv_timer_create timer_create
"""
code+=source[source.index('#define VIEW_W'):source.index('static img_fmt_t fmt_of')]
code+='static void scan_folder(void) {s_count=1;s_idx=0;strcpy(s_list[0],"/missing/very_long_image_filename_to_check_bounds.jpg");}\n'
for signature in ('static img_fmt_t fmt_of(', 'static void free_media(', 'static void fit_image(', 'static void decode_now(', 'static void load_current(', 'void ui_image_viewer_stop(', 'static void on_screen_delete(', 'void ui_image_viewer_open('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_image_viewer_open();assert(s_decode_timer&&s_loading);lv_obj_update_layout(s_screen);
  lv_area_t area,name;lv_obj_get_coords(s_area,&area);lv_obj_get_coords(s_hdr,&name);
  assert(name.y1>=UI_CHROME_HEADER_H&&name.y2<area.y1);assert(area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_color_eq(lv_obj_get_style_bg_color(s_area,0),current_theme.bg_primary));
  lv_timer_t *timer=s_decode_timer;decode_now(timer);lv_timer_delete(timer);assert(!s_decode_timer&&!s_loading);assert(lv_obj_get_child_count(s_area)==1);
  lv_obj_t *image=lv_image_create(s_area);fit_image(image,1920,1080);assert(lv_image_get_scale_x(image)<LV_SCALE_NONE);fit_image(image,8,8);assert(lv_image_get_scale_x(image)==LV_SCALE_NONE);
  fail_timer=true;load_current();assert(!s_decode_timer&&strstr(lv_label_get_text(s_loading),"unavailable"));fail_timer=false;
  s_blob=malloc(32);assert(s_blob);s_raw_dsc.data=s_blob;
  lv_obj_t *old=lv_obj_create(NULL);lv_obj_add_event_cb(old,on_screen_delete,LV_EVENT_DELETE,NULL);lv_obj_delete(old);assert(s_blob&&s_area);
  ui_image_viewer_stop();ui_image_viewer_stop();assert(!s_blob&&!s_area&&!s_loading&&!s_decode_timer);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_screen);
 }
 puts("PASS: image viewer shared chrome/themes, long names, fit bounds, decoder failure, timer failure, media cleanup and stale deletion");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
