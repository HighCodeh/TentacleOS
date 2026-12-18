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

"""Validate speaker playback geometry and detached-screen cleanup."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "speaker"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/audio/speaker_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n")
(WORK / "esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
(WORK / "assets_manager.h").write_text(NOTICE+'#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p) {(void)p;return NULL;}\n')
def function(signature):
 start=source.index(signature);opening=source.index("{",start);end=opening+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "control_skin_ui.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "esp_log.h"
static const char *TAG="TEST";
ui_theme_t current_theme;
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h){(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
#define N_EQ 12
#define NP_TIMER_MS 60
static lv_obj_t *s_screen,*s_nowplaying,*s_eq[N_EQ],*s_progress,*s_np_title,*s_np_count;
static lv_timer_t *s_np_timer;
static bool s_cancel;
static float s_eq_disp[N_EQ];
typedef struct {const char *name;int count;} speaker_catalog_song_t;
static void np_timer_cb(lv_timer_t *t) {(void)t;}
static void speaker_np_input(void) {}
static void ui_input_set_screen_handler(void (*f)(void),void *ctx) {(void)f;(void)ctx;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *screen) {*owner=screen;lv_screen_load(screen);}
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
lv_obj_t *ui_chrome_header_overlay(lv_obj_t *p,const char *text,const char *icon) {(void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {(void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
"""
code+=source[source.index("#define PLAY_TITLE_Y"):source.index("static bool nowplaying_open")]
for signature in ("static lv_obj_t *make_eq_bar(","static bool nowplaying_open(","void ui_speaker_close("):
 code+=function(signature)
code+=r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 speaker_catalog_song_t song={"This is a long song name that must not cover the graph",100};
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);assert(nowplaying_open(&song));lv_obj_update_layout(s_nowplaying);
  int last=UI_CHROME_HEADER_H-1;
  for(unsigned i=2;i<lv_obj_get_child_count(s_nowplaying);++i) {
   lv_area_t a;lv_obj_get_coords(lv_obj_get_child(s_nowplaying,i),&a);
   assert(a.x1>=0 && a.x2<ui_screen_w());assert(a.y1>last && a.y2<ui_screen_h()-UI_CHROME_FOOTER_H);last=a.y2;
  }
  ui_speaker_close();assert(s_cancel && !s_np_timer && !s_screen && s_nowplaying==lv_screen_active());
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);ui_speaker_close();assert(!s_nowplaying);ui_speaker_close();
 }
 puts("PASS: speaker long title, non-overlapping plot/progress/footer, both orientations/themes, idempotent close of retained screens");
}
"""
(WORK / "test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI / "include",UI / "components/chrome/include",UI / "components/button/include",ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
 command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
