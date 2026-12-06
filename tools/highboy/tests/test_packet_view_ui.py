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

"""Exercise production packet-view geometry with LVGL, without a radio."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT / "firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE / "packet-view"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI / "screens/wifi/wifi_packets_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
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
ui_theme_t current_theme;
typedef enum {WIFI_ANALYSIS_BAND_DUAL,WIFI_ANALYSIS_BAND_2G,WIFI_ANALYSIS_BAND_5G} wifi_analysis_band_t;
typedef enum {WIFI_SNIFFER_TYPE_RAW,WIFI_SNIFFER_TYPE_BEACON,WIFI_SNIFFER_TYPE_EAPOL} wifi_sniffer_type_t;
#define WIFI_SPECTRUM_BIN_COUNT 39
static lv_obj_t *s_screen,*s_status_label,*s_total_label,*s_types_label,*s_detail_label,*s_axis_label,*s_scale_label,*s_plot;
static int s_mode_idx,s_view,s_visible_start,s_visible_count;
#define VIEW_LIVE 1
static unsigned s_spectrum_scale=16;
static void clear_live_refs(void) {}
#define ESP_LOGE(...) ((void)0)
#define NOTIFY_WARNING 1
static void notify(int type,const char *text) {(void)type;(void)text;}
static void reset_spectrum_state(void) {}
static void spectrum_draw_event(lv_event_t *e) {(void)e;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *text,const char *icon) {
 (void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;
}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {
 (void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;
}
"""
code+=source[source.index("#define STATUS_TOP"):source.index("static const char *const MODE_ICONS")]
for signature in ("static const char *band_name(","static lv_obj_t *make_label(","static void configure_visible_bins(","static void build_spectrum_plot(","static bool build_live_view("):
 code+=function(signature)
code+=r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(s_screen,0,0);lv_obj_set_style_border_width(s_screen,0,0);lv_screen_load(s_screen);
  for(unsigned mode=0;mode<MODES_COUNT;++mode) {
   assert(build_live_view(mode));
   lv_label_set_text(s_detail_label,"A very long PCAP path that must not cover the footer or other labels");
   lv_label_set_text(s_total_label,"4294967295 packets / 999999 packets/s");
   lv_obj_update_layout(s_screen);
   lv_obj_t *items[]={s_status_label,s_scale_label,s_plot,s_axis_label,s_total_label,s_types_label,s_detail_label};
   for(unsigned i=0;i<sizeof(items)/sizeof(items[0]);++i) {
    lv_area_t a;lv_obj_get_coords(items[i],&a);
    assert(a.x1>=0 && a.x2<ui_screen_w());
    assert(a.y1>=UI_CHROME_HEADER_H && a.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
    if(i>2) {lv_area_t prev;lv_obj_get_coords(items[i-1],&prev);assert(a.y1>prev.y2);}
   }
   lv_area_t a,b;lv_obj_get_coords(s_status_label,&a);lv_obj_get_coords(s_scale_label,&b);assert(a.x2<b.x1);
  }
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: Packet Lab six modes, long labels, shared chrome bounds, both orientations and themes");
}
"""
(WORK / "test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI / "include",UI / "components/chrome/include",ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
 command += ["-I"+str(folder)]
command += [str(WORK / "test.c"),str(BASE / "build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK / "test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK / "test")],check=True,timeout=30)
