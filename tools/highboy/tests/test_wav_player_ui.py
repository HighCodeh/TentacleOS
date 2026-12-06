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

"""Validate WAV player layout and shared controls in both orientations/themes."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "wav-player"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/audio/wav_player_ui.c").read_text()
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
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "button_ui.h"
#include "esp_log.h"
static const char *TAG="TEST";
ui_theme_t current_theme;
static lv_obj_t *s_screen,*s_bars[12],*s_pfill,*s_t_cur,*s_t_tot,*s_play_ic,*s_fname,*s_fmt,*s_idx_lbl,*s_prev_lbl,*s_next_lbl;
static lv_timer_t *s_refresh_timer;
static int s_index=-1,s_left_ms,s_right_ms,s_vol;
static bool s_pending_play,s_vol_dirty;
static char s_path[256];
static struct {int volume;} g_config_system={50};
static const char *ui_wav_library_path(int index) {(void)index;return NULL;}
static void refresh_track_labels(void) {
 lv_label_set_text(s_prev_lbl,"A very very very long previous recording.wav");
 lv_label_set_text(s_next_lbl,"A very very very long next recording.wav");
}
static void refresh_timer_cb(lv_timer_t *t) {(void)t;}
static void start_playback(void) {}
static void audio_i2s_set_volume(uint8_t v) {(void)v;}
static void wav_player_input(void) {}
static void ui_input_set_screen_handler(void (*fn)(void),void *ctx) {(void)fn;(void)ctx;}
static void ui_screen_load_owned(lv_obj_t **owner,lv_obj_t *screen) {*owner=screen;lv_screen_load(screen);}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *text,const char *icon) {(void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {(void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
"""
code+=source[source.index("#define REFRESH_TIMER_MS"):source.index("typedef struct")]
code+=function("static lv_obj_t *transport_btn(")+function("void ui_wav_player_open(")
code+=r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void inside(lv_obj_t *o,lv_obj_t *parent) {
 lv_area_t a,b;lv_obj_get_coords(o,&a);lv_obj_get_coords(parent,&b);
 if(a.x1<b.x1||a.x2>b.x2||a.y1<b.y1||a.y2>b.y2) fprintf(stderr,"child %d,%d..%d,%d parent %d,%d..%d,%d\n",a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
 assert(a.x1>=b.x1 && a.x2<=b.x2 && a.y1>=b.y1 && a.y2<=b.y2);
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 strcpy(s_path,"/sdcard/recordings/This is a very very long recording filename.wav");
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_wav_player_open();lv_obj_update_layout(s_screen);
  lv_obj_t *body=lv_obj_get_child(s_screen,2);
  for(unsigned i=0;i<lv_obj_get_child_count(body);++i) inside(lv_obj_get_child(body,i),body);
  inside(s_fname,body);inside(s_prev_lbl,lv_obj_get_parent(s_prev_lbl));inside(s_next_lbl,lv_obj_get_parent(s_next_lbl));
  assert(lv_obj_get_height(s_fname)==lv_font_get_line_height(&lv_font_montserrat_14));
  lv_timer_delete(s_refresh_timer);s_refresh_timer=NULL;
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 puts("PASS: WAV player long filenames and queue, shared controls, portrait/landscape and themes");
}
"""
test=WORK / "test.c"
test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI / "include",UI / "components/button/include",UI / "components/chrome/include",ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I"+str(folder)]
command += [str(test)]
for component in ("button/button_ui.c","button/control_skin_ui.c","button/control_glyphs.c"):
    command += [str(UI / "components" / component)]
command += [str(BASE / "build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
