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

"""Exercise file browser list/grid geometry and pooled selection with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "files-ui"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/files/files_ui.c").read_text()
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
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "control_skin_ui.h"
#include "esp_log.h"
#include "assets_manager.h"
static const char *TAG="TEST";
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static int allocation_count, fail_at;
static void *heap_caps_malloc(size_t size,int caps) {
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 return ++allocation_count==fail_at?NULL:malloc(size);
}
ui_theme_t current_theme;
typedef struct {lv_obj_t *text_area;} text_viewer_t;
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *text,const char *icon) {(void)text;(void)icon;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *text) {(void)text;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
"""
code+=source[source.index("#define HEADER_H"):source.index("static void files_hold_tick_cb")]
for signature in ("static bool files_alloc(","static void files_free(","void ui_files_close(","static const char *entry_icon(","static lv_color_t entry_color(","static void fmt_size(","static const char *cur_name(","static void style_item(","static void fill_peek_empty(","static void fill_peek(","static void fill_glabel(","static void hide_obj(","static void show_obj(","static void populate_row(","static void populate_tile(","static void refresh_selection(","static lv_obj_t *plain(","static void build_header(","static void build_pathbar(","static lv_obj_t *type_icon(","static lv_obj_t *make_row_pool(","static void build_list(","static lv_obj_t *make_tile_pool(","static void build_grid(","static void build_peek(","static void build_footer("):
    code+=function(signature)
code+=r"""
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void inside(lv_obj_t *o,lv_obj_t *parent) {
 lv_area_t a,b;lv_obj_get_coords(o,&a);lv_obj_get_coords(parent,&b);
 if(a.x1<b.x1||a.x2>b.x2||a.y1<b.y1||a.y2>b.y2) fprintf(stderr,"child %d,%d..%d,%d parent %d,%d..%d,%d\n",a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
 assert(a.x1>=b.x1 && a.x2<=b.x2 && a.y1>=b.y1 && a.y2<=b.y2);
}
static void descendants(lv_obj_t *parent) {
 for(unsigned i=0;i<lv_obj_get_child_count(parent);++i) {
  lv_obj_t *child=lv_obj_get_child(parent,i);
  if(lv_obj_has_flag(child,LV_OBJ_FLAG_HIDDEN))continue;
  inside(child,parent);descendants(child);
 }
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int failure=1;failure<=3;++failure) {
  allocation_count=0;fail_at=failure;assert(!files_alloc());files_free();
  assert(!s_entries && !s_vol_idx && !s_vbuf);
 }
 fail_at=0;
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) for(int view=0;view<2;++view) {
  assert(files_alloc());
  for(int i=0;i<MAX_ENTRIES;++i) {snprintf(s_entries[i].name,MAX_NAME,"Very long file name number %d with some more text.sub",i);s_entries[i].type=FT_SUB;s_entries[i].size=123456789;s_entries[i].is_dir=false;s_vol_idx[i]=0;}
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);s_view=view;s_count=MAX_ENTRIES;s_sel=s_top=0;s_depth=3;
  strcpy(s_cwd,"/sdcard/a very long directory name/another long directory name");
  s_pk_name=NULL;s_gl_name=NULL;
  build_header();build_pathbar();
  if(view==VIEW_LIST) {build_list();build_peek();} else build_grid();
  build_footer("OK open   BACK up   hold OK: view");refresh_selection();lv_obj_update_layout(s_screen);
  descendants(lv_obj_get_child(s_screen,1));
  for(int selected=0;selected<MAX_ENTRIES;selected+=MAX_ENTRIES-1) {
   s_sel=selected;refresh_selection();lv_obj_update_layout(s_screen);
   if(view==VIEW_LIST) {
    assert(s_sel>=s_top && s_sel<s_top+s_list_visible);
    for(int j=0;j<s_list_visible;++j) {descendants(s_row[j]);inside(s_row[j],lv_obj_get_parent(s_row[j]));}
    descendants(lv_obj_get_parent(s_pk_meta));
    lv_area_t list,peek;lv_obj_get_coords(s_list_window.content,&list);lv_obj_get_coords(lv_obj_get_parent(s_pk_meta),&peek);assert(list.y2<peek.y1);
   } else {
    assert(s_sel>=s_top && s_sel<s_top+s_grid_rows*s_grid_cols);
    for(int j=0;j<s_grid_rows*s_grid_cols && s_top+j<s_count;++j) {descendants(s_tile[j]);inside(s_tile[j],lv_obj_get_parent(s_tile[j]));}
    descendants(lv_obj_get_parent(s_gl_name));
   }
  }
  s_count=0;refresh_selection();lv_obj_update_layout(s_screen);
  if(view==VIEW_LIST) assert(strcmp(lv_label_get_text(s_pk_name),"(empty)")==0);
  s_count=MAX_ENTRIES;s_sel=MAX_ENTRIES-1;
  char selected[MAX_NAME];strcpy(selected,s_entries[s_sel].name);
  ui_files_close();ui_files_close();
  assert(!s_entries && !s_vol_idx && !s_vbuf);
  assert(strcmp(s_resume_name,selected)==0);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
 }
 puts("PASS: Files common chrome, path, long names, 96-entry list/grid selection and empty state in both orientations/themes");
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
