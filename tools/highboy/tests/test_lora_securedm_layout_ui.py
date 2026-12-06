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

"""Secure DM shared contact list with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"lora-securedm-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/lora/lora_securedm_ui.c").read_text()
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
#define MESHCORE_NAME_MAX 40
#define EXT_RAM_BSS_ATTR
typedef int lora_proto_t;
#define LORA_PROTO_NONE 0
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index('#define HDR_TITLE'):source.index('void ui_lora_securedm_close(')]
for signature in ('static lv_obj_t *make_seal(', 'static void add_bubble(', 'static void build_list_container(', 'static void make_contact_row(', 'static void row_style(', 'static void select_contact('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);s_contact_count=DM_MAX_CONTACTS;
  build_list_container(s_screen);assert(s_list);
  for(int i=0;i<s_contact_count;++i){snprintf(s_contacts[i].name,sizeof(s_contacts[i].name),"Very long secure contact name %d",i);snprintf(s_contacts[i].fp,sizeof(s_contacts[i].fp),"ABCD 0123");make_contact_row(s_list,i,&s_contacts[i]);}
  lv_obj_update_layout(s_screen);
  lv_area_t list;lv_obj_get_coords(s_list,&list);assert(list.y1>=UI_CHROME_HEADER_H&&list.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  for(int i=0;i<s_contact_count;++i){select_contact(i);lv_obj_update_layout(s_screen);assert(s_rows[i]);lv_area_t area;lv_obj_get_coords(s_rows[i],&area);assert(area.x1>=0&&area.x2<ui_screen_w());}
  lv_obj_clean(s_list);
  for(int outgoing=0;outgoing<2;++outgoing) {
   add_bubble(s_list,outgoing,"A long private message that should wrap correctly in portrait and landscape without clipping metadata.","12:34");
   lv_obj_update_layout(s_screen);
   lv_obj_t *row=lv_obj_get_child(s_list,outgoing),*bubble=lv_obj_get_child(row,0);
   assert(row&&bubble&&lv_obj_get_child_count(bubble)==2);
   lv_obj_t *body=lv_obj_get_child(bubble,0),*meta=lv_obj_get_child(bubble,1);
   lv_area_t b,m,t;lv_obj_get_coords(bubble,&b);lv_obj_get_coords(meta,&m);lv_obj_get_coords(body,&t);
   assert(b.x1>=0&&b.x2<ui_screen_w());assert(m.y1>t.y2&&m.y2<=b.y2);
   assert(lv_obj_get_child_count(meta)==(outgoing?1:2));
  }
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 puts("PASS: Secure DM 32 shared contact rows, long names, focus/scroll and both orientations/themes");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/file_icon/include",UI/"components/waves/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/list/ui_list.c"),str(UI/"components/file_icon/file_icon_ui.c"),str(UI/"components/waves/waves_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)

# Exercise the group-chat consumer against the same shared surface.
source=(UI/"screens/lora/lora_chat_ui.c").read_text()
chat=code[:code.index('#define HDR_TITLE')]+r'''
#include <string.h>
#define CHAT_ROWS_MAX 4
#define CHAT_BATCH 2
static lv_obj_t *s_chat_list,*s_chat_empty;
static bool s_chat_follow;
static uint16_t s_chat_new;
typedef struct {bool outgoing,has_rf;char who[32],text[256];int rssi_dbm,snr_db;} lora_msg_t;
static bool fail_label;
static lv_obj_t *checked_label(lv_obj_t *parent) {
 if(fail_label){fail_label=false;return NULL;}return lv_label_create(parent);
}
#define lv_label_create checked_label
'''
for signature in ('static lv_obj_t *\nchat_label(', 'static void add_bubble(const lora_msg_t *message) {'):
    chat+=function(signature)
chat+=r'''
#undef lv_label_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.bg_primary=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.border_accent=lv_color_hex(0x008888)};
  lv_obj_t *screen=ui_chrome_screen_create();lv_screen_load(screen);
  s_chat_list=ui_list_create(screen);lv_obj_set_size(s_chat_list,LV_PCT(100),180);
  s_chat_empty=lv_label_create(s_chat_list);s_chat_follow=false;s_chat_new=0;
  lora_msg_t msg={.outgoing=true,.has_rf=true,.who="direct",.text="A long message with radio metadata that must stay inside the bubble in both display orientations.",.rssi_dbm=-75,.snr_db=8};
  fail_label=true;add_bubble(&msg);assert(s_chat_empty&&lv_obj_get_child_count(s_chat_list)==1);
  for(int i=0;i<8;++i){msg.outgoing=i%2;add_bubble(&msg);}
  assert(!s_chat_empty&&s_chat_new==8&&lv_obj_get_child_count(s_chat_list)==CHAT_ROWS_MAX);
  lv_obj_update_layout(screen);
  for(unsigned i=0;i<CHAT_ROWS_MAX;++i) {
   lv_obj_t *row=lv_obj_get_child(s_chat_list,i),*bubble=lv_obj_get_child(row,0);
   assert(lv_obj_get_child_count(bubble)==3);
   lv_obj_t *meta=lv_obj_get_child(bubble,2);assert(strstr(lv_label_get_text(meta),"-75 dBm"));
   lv_area_t b,m;lv_obj_get_coords(bubble,&b);lv_obj_get_coords(meta,&m);
   assert(b.x1>=0&&b.x2<ui_screen_w()&&m.y2<=b.y2);
  }
  fail_label=true;add_bubble(&msg);assert(lv_obj_get_child_count(s_chat_list)==CHAT_ROWS_MAX&&s_chat_new==8);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(screen);
 }
 puts("PASS: shared LoRa chat bubbles, metadata, wrapping, bounded history and allocation failure preserving prior messages");
}
'''
(WORK/"test.c").write_text(NOTICE+chat)
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
