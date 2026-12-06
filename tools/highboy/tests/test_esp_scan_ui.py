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

"""Validate the ESP scan presentation inside shared chrome in both orientations/themes."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "esp-scan"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/wifi/ui_wifi_esp_scan.c").read_text()
NOTICE = source.split("#include", 1)[0]
for name, text in {
    "esp_err.h": "typedef int esp_err_t;\n#define ESP_OK 0",
    "esp_log.h": "#define ESP_LOGE(tag, ...) ((void)(tag))",
    "assets_manager.h": '#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *path) { (void)path;return NULL; }',
}.items():
    (WORK / name).write_text(NOTICE + "#pragma once\n" + text + "\n")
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
ui_theme_t current_theme;
typedef struct {int count,error;unsigned revision;} wifi_scan_view_status_t;
typedef struct {unsigned score;int ssid_state;char ssid[33],vendor[32];unsigned char mac[6];int rssi_avg;} spi_wifi_quick_record_t;
#define SPI_WIFI_QUICK_SSID_KNOWN 1
static wifi_scan_view_status_t scan_status;
static spi_wifi_quick_record_t scan_record;
static void wifi_scan_view_get_status(wifi_scan_view_status_t *s) {*s=scan_status;}
static int wifi_scan_view_get_record(int i,spi_wifi_quick_record_t *r) {(void)i;*r=scan_record;return ESP_OK;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return ESP_OK;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *title,const char *icon) {
 (void)title;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;
}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {
 (void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;
}
static void waves_create(lv_obj_t *p,lv_align_t a,int x,int y,const char *s,const char *i) {(void)p;(void)a;(void)x;(void)y;(void)s;(void)i;}
"""
code += source[source.index("#define SCAN_ICON"):source.index("static void build(void);")]
code += "static void show_result(void);\n"
for signature in ("static lv_obj_t *add_text(const char *text, int32_t y, lv_color_t color, const lv_font_t *font) {", "static void show_result(void) {", "static void build(void) {"):
    code += function(signature)
code += r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void bounds(lv_obj_t *o) {
 lv_area_t a;lv_obj_get_coords(o,&a);
 if (!(a.x1>=0 && a.x2<ui_screen_w() && a.y1>=UI_CHROME_HEADER_H && a.y2<ui_screen_h()-UI_CHROME_FOOTER_H))
  fprintf(stderr,"bounds: %d,%d..%d,%d at %dx%d\n",a.x1,a.y1,a.x2,a.y2,ui_screen_w(),ui_screen_h());
 assert(a.x1>=0 && a.x2<ui_screen_w());assert(a.y1>=UI_CHROME_HEADER_H && a.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 scan_record=(spi_wifi_quick_record_t){.score=100,.ssid_state=SPI_WIFI_QUICK_SSID_KNOWN,.rssi_avg=-65};
 strlcpy(scan_record.ssid,"Long network name abcdefghijklmno",sizeof(scan_record.ssid));strcpy(scan_record.vendor,"Espressif Systems Ltd");
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.text_main=lv_color_hex(light?0x101010:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(s_screen,0,0);lv_obj_set_style_border_width(s_screen,0,0);lv_screen_load(s_screen);
  for(int phase=0;phase<UI_WIFI_ESP_SCAN_PHASE_COUNT;++phase) for(int empty=0;empty<2;++empty) {
   s_phase=phase;s_count=empty?0:1;build();lv_obj_update_layout(s_screen);
   uint32_t count=lv_obj_get_child_count(s_screen);
   for(uint32_t i=1;i+1<count;++i) bounds(lv_obj_get_child(s_screen,i));
  }
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 puts("PASS: ESP scan ready/search/result/empty states inside common chrome, long SSID, both themes and orientations");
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
