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

"""Exercise IR send file card and timer ownership with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "ir-send-layout"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/infrared/ir_send_ui.c").read_text()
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
#include "ui_list.h"
#include "ui_scroll.h"
#include "control_skin_ui.h"
ui_theme_t current_theme;
static lv_timer_t *s_send_timer,*s_tick_timer;
#define FILE_ROWS 3
static lv_obj_t *s_list;
static ui_list_row_t s_rows[FILE_ROWS];
static ui_list_window_t s_window;
static int s_sel,s_count;
static struct {char name[64],proto[32];} s_entries[64];
static const char *sel_name(void) {return "An infrared filename that exceeds the complete screen width.ir";}
static const char *sel_proto(void) {return "A very long protocol description";}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index("#define CONTENT_MARGIN"):source.index("#define STATUS_SENDING")]
for signature in ("static void stop_send_timer(","void ui_ir_send_close(","static lv_obj_t *build_cartridge(","static void refresh_list("):
 code+=function(signature)
code+=r"""
static void tick(lv_timer_t *t) {(void)t;}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  lv_obj_t *screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(screen,0,0);lv_obj_set_style_border_width(screen,0,0);lv_screen_load(screen);
  lv_obj_t *card=build_cartridge(screen);assert(card);lv_obj_update_layout(screen);
  lv_area_t area;lv_obj_get_coords(card,&area);
  assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  for(unsigned i=0;i<lv_obj_get_child_count(card);++i) {
   lv_area_t child;lv_obj_get_coords(lv_obj_get_child(card,i),&child);
   assert(child.x1>=area.x1&&child.x2<=area.x2&&child.y1>=area.y1&&child.y2<=area.y2);
  }
  lv_obj_delete(card);
  s_list=ui_list_create(screen);s_window=ui_list_window_create(s_list);
  for(int i=0;i<FILE_ROWS;++i) {ui_list_entry_t entry={.title="",.detail="",.icon=FILE_ICON_IR};s_rows[i]=ui_list_row_create(s_list,&entry);assert(s_rows[i].root);}
  s_count=64;for(int i=0;i<s_count;++i) {snprintf(s_entries[i].name,sizeof(s_entries[i].name),"Capture %02d.ir",i);snprintf(s_entries[i].proto,sizeof(s_entries[i].proto),"NEC");}
  for(s_sel=0;s_sel<s_count;++s_sel) {
   refresh_list();lv_obj_update_layout(screen);int matches=0;
   for(int i=0;i<FILE_ROWS;++i) if(!lv_obj_has_flag(s_rows[i].root,LV_OBJ_FLAG_HIDDEN)&&!strcmp(lv_label_get_text(s_rows[i].title),s_entries[s_sel].name))++matches;
   assert(matches==1);
  }
  s_count=0;s_sel=0;refresh_list();for(int i=0;i<FILE_ROWS;++i)assert(lv_obj_has_flag(s_rows[i].root,LV_OBJ_FLAG_HIDDEN));
  s_send_timer=lv_timer_create(tick,1000,NULL);s_tick_timer=lv_timer_create(tick,50,NULL);
  ui_ir_send_close();ui_ir_send_close();assert(!s_send_timer&&!s_tick_timer);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(screen);
 }
 puts("PASS: IR send common file card, long names/protocols, chrome bounds and timer shutdown");
}
"""
test=WORK/"test.c";test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/button/include",UI/"components/chrome/include",UI/"components/file_icon/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I"+str(folder)]
command += [str(test)]
for component in ("list/ui_list.c","scroll/ui_scroll.c","file_icon/file_icon_ui.c","button/control_skin_ui.c","button/control_glyphs.c"):
    command += [str(UI/"components"/component)]
command += [str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
