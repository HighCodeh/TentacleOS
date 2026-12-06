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

"""Exercise text viewer scroll bounds and content replacement with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "text-viewer"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "components/text_viewer/text_viewer_ui.c").read_text()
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
#include "text_viewer_ui.h"
ui_theme_t current_theme;
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *text,const char *icon) {(void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {(void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 char text[2048];text[0]=0;for(int i=0;i<50;++i) strcat(text,"Long line with words that wrap around\n");
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  lv_obj_t *root=lv_obj_create(NULL);lv_obj_set_style_pad_all(root,0,0);lv_obj_set_style_border_width(root,0,0);lv_screen_load(root);
  text_viewer_t viewer=text_viewer_create(root,"A very long text filename with several words.txt");
  assert(viewer.screen && viewer.text_area && viewer.line_label);
  text_viewer_set_text(&viewer,text);lv_obj_update_layout(root);
  assert(lv_obj_get_y(viewer.text_area)>UI_CHROME_HEADER_H);
  assert(lv_obj_get_y(viewer.text_area)+lv_obj_get_height(viewer.text_area)<=ui_screen_h()-UI_CHROME_FOOTER_H);
  lv_obj_t *label=lv_obj_get_child(viewer.text_area,0);lv_area_t a,b;lv_obj_get_coords(label,&a);lv_obj_get_coords(viewer.text_area,&b);
  assert(a.x1>=b.x1 && a.x2<=b.x2-UI_SCROLL_GUTTER);
  assert(lv_color_eq(lv_obj_get_style_text_color(label,0),current_theme.text_main));
  assert(lv_obj_get_scroll_dir(viewer.text_area)==LV_DIR_VER);
  assert(lv_obj_get_scroll_bottom(viewer.text_area)>0);
  ui_scroll_move(viewer.text_area,INT32_MAX);assert(lv_obj_get_scroll_bottom(viewer.text_area)==0);
  ui_scroll_move(viewer.text_area,INT32_MIN);assert(lv_obj_get_scroll_y(viewer.text_area)==0);
  text_viewer_set_text(&viewer,"abc\ndef");assert(strcmp(lv_label_get_text(viewer.line_label),"2 lines  |  7 bytes")==0);
  text_viewer_set_text(&viewer,NULL);assert(strcmp(lv_label_get_text(viewer.line_label),"1 lines  |  0 bytes")==0);
  lv_obj_update_layout(root);assert(lv_obj_get_scroll_y(viewer.text_area)==0);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(root);
 }
 text_viewer_set_text(NULL,"ignored");
 puts("PASS: text viewer long content, metadata reset, bounded vertical scroll and orientations/themes");
}
"""
test=WORK/"test.c";test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/text_viewer/include",UI/"components/chrome/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I"+str(folder)]
command += [str(test),str(UI/"components/text_viewer/text_viewer_ui.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
