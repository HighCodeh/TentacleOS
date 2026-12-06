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

"""LoRa telemetry layout with real LVGL and mocked radio samples."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"lora-telemetry-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/lora/lora_telemetry_ui.c").read_text()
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
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define NOTIFY_WARNING 1
#define SCREEN_LORA_CHAT 1
#define EXT_RAM_BSS_ATTR
typedef struct {lv_obj_t *content;} menu_component_t;
typedef struct {uint16_t nb_pkt_received,nb_crc_error,nb_header_error;} sx1262_stats_t;
typedef struct {int ignored;} input_event_t;
static void lora_telemetry_input(const input_event_t *e,void *c) {(void)e;(void)c;}
static void ui_input_set_screen_handler(void (*f)(const input_event_t *,void *),void *c) {(void)f;(void)c;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *root) {(void)owner;lv_screen_load(root);}
static void menu_component_attach_scroll(menu_component_t *m,lv_obj_t *screen,lv_obj_t *root) {(void)screen;m->content=root;}
static void sample_once(bool *run,bool *has,int16_t *rssi,sx1262_stats_t *stats) {*run=true;*has=true;*rssi=-70;*stats=(sx1262_stats_t){.nb_pkt_received=5};}
static void refresh_neighbors(void) {}
static void spark_tick_cb(lv_timer_t *timer) {(void)timer;}
static int errors;
static void ui_switch_screen(int screen) {(void)screen;}
static void notify(int type,const char *text) {(void)type;(void)text;++errors;}
static bool fail_timer;
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index('#define SPARK_MS'):source.index('static int spark_x(')]
for signature in ('static int spark_x(', 'static int spark_y(', 'void ui_lora_telemetry_close(', 'static void screen_deleted(', 'static void rebuild_points(', 'static uint8_t rssi_to_amp(', 'static void paint_stats(', 'static lv_obj_t *make_panel(', 'void ui_lora_telemetry_open('):code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_lora_telemetry_open();assert(s_screen&&s_spark_timer);lv_obj_update_layout(s_screen);
  lv_area_t area;lv_obj_get_coords(s_scroll.content,&area);assert(area.y1==UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  for(int i=0;i<NB_MAX;++i){lv_obj_remove_flag(s_chips[i],LV_OBJ_FLAG_HIDDEN);lv_label_set_text(s_chip_name[i],"A very long mesh node name that must not overlap");lv_label_set_text(s_chip_val[i],"-120.5");}
  lv_obj_update_layout(s_screen);
  for(int i=0;i<NB_MAX;++i){lv_area_t row;lv_obj_get_coords(s_chips[i],&row);assert(row.x1>=0&&row.x2<ui_screen_w());}
  ui_scroll_move(s_scroll.content,100000);lv_obj_update_layout(s_screen);assert(lv_obj_get_scroll_y(s_scroll.content)>0);
  ui_lora_telemetry_close();ui_lora_telemetry_close();assert(!s_spark_timer);
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);assert(!s_screen);
 }
 fail_timer=true;ui_lora_telemetry_open();assert(!s_screen&&!s_spark_timer&&errors==1);
 puts("PASS: telemetry shared cards/neighbor rows, scroll, both orientations/themes, timer failure and close");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/file_icon/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/list/ui_list.c"),str(UI/"components/file_icon/file_icon_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
