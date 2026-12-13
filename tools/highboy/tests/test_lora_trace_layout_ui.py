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

"""LoRa traceroute rows and navigation; mesh acquisition is mocked."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"lora-trace-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/lora/lora_traceroute_ui.c").read_text()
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
#include "waves_ui.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define MT_TRACE_MAX_HOPS 32
#define MT_NODEDB_LONG_NAME_LEN 40
#define EXT_RAM_BSS_ATTR
static void resolve_hop_name(uint32_t id,char *out,size_t size) {snprintf(out,size,"Node with a long name %lu",(unsigned long)id);}
static void collect_nodes(void) {}
static void mt_mod_traceroute_cancel(void) {}
static void ui_lora_traceroute_close(void);
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index('#define POLL_MS'):source.index('void ui_lora_traceroute_close(')]
for signature in ('static const char *hop_role(', 'static void make_hop_row(', 'static void pick_style_row(', 'static void pick_select(', 'static void centered_note(', 'static void build_picker(', 'static void build_result(', 'static bool build_tracing(', 'void ui_lora_traceroute_close(', 'static void screen_deleted('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);s_pick_count=PICK_MAX;
  for(int i=0;i<PICK_MAX;++i){snprintf(s_picks[i].name,sizeof(s_picks[i].name),"Very long node name for route number %d",i);s_picks[i].num=i;}
  snprintf(s_target_name,sizeof(s_target_name),"%.39s","Very long target node name for traceroute");
  assert(build_tracing());lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<lv_obj_get_child_count(s_screen);++i) {
   lv_obj_t *child=lv_obj_get_child(s_screen,i);
   if(i==0||i==lv_obj_get_child_count(s_screen)-1)continue;
   lv_area_t area;lv_obj_get_coords(child,&area);assert(area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  }
  lv_obj_clean(s_screen);
  build_picker();assert(s_pick_list);lv_obj_update_layout(s_screen);
  for(int i=0;i<PICK_MAX;++i){pick_select(i);lv_obj_update_layout(s_screen);assert(s_pick_rows[i]);lv_area_t area;lv_obj_get_coords(s_pick_rows[i],&area);assert(area.x1>=0&&area.x2<ui_screen_w());}
  lv_obj_clean(s_screen);s_hop_count=MT_TRACE_MAX_HOPS;
  for(int i=0;i<s_hop_count;++i)s_hops[i]=i;
  build_result();assert(s_result_list);lv_obj_update_layout(s_screen);assert(lv_obj_get_child_count(s_result_list)==MT_TRACE_MAX_HOPS);
  ui_scroll_move(s_result_list,100000);lv_obj_update_layout(s_screen);assert(lv_obj_get_scroll_y(s_result_list)>0);
  lv_obj_t *last=lv_obj_get_child(s_result_list,MT_TRACE_MAX_HOPS-1);lv_area_t area;lv_obj_get_coords(last,&area);assert(area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: traceroute shared picker, all hops reachable, long names and both orientations/themes");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/file_icon/include",UI/"components/waves/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/list/ui_list.c"),str(UI/"components/file_icon/file_icon_ui.c"),str(UI/"components/waves/waves_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
