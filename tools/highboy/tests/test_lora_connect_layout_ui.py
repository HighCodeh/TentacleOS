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

"""LoRa Companion presentation with mocked connection service."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"lora-connect-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/lora/lora_chat_ui.c").read_text()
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
#include "waves_ui.h"
#include "assets_manager.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}
static const char *TAG="TEST";
#define NOTIFY_WARNING 1
#define BADGE_SIZE 28
#define BADGE_ICON_PX 18
#define DOTS_STEP_MS 340
#define DOTS_MAX 3
#define CONNECT_POLL_MS 1000
#define ENTRY_MS 220
#define LORA_PROTO_MESHCORE 1
static const char *PROTOS[]={"Meshtastic","MeshCore"};
static int s_proto,starts,errors;
static bool linked,s_linked,fail_timer;
static lv_obj_t *s_screen,*s_status_label;
static lv_timer_t *s_connect_timer;
static bool lora_session_app_connected(void) {return linked;}
static void lora_session_app_connect(void) {++starts;}
static int proto_for_sel(int proto) {return proto;}
static unsigned meshcore_phoneapi_get_pin(void) {return 123456;}
static void connect_poll_cb(lv_timer_t *t) {(void)t;}
static void notify(int type,const char *text) {(void)type;(void)text;++errors;}
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
for signature in ('static lv_obj_t *make_badge(', 'static lv_obj_t *make_companion_card(', 'static void conn_dots_cb(', 'static void build_connect('):code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) for(int is_linked=0;is_linked<2;++is_linked) for(int proto=0;proto<2;++proto) {
  linked=is_linked;s_proto=proto;lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=ui_chrome_screen_create();lv_screen_load(s_screen);build_connect();lv_obj_update_layout(s_screen);
  for(unsigned i=1;i<lv_obj_get_child_count(s_screen)-1;++i){lv_area_t area;lv_obj_get_coords(lv_obj_get_child(s_screen,i),&area);assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);}
  if(s_connect_timer){lv_timer_delete(s_connect_timer);s_connect_timer=NULL;}
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 fail_timer=true;linked=false;s_screen=ui_chrome_screen_create();int before=starts;build_connect();assert(starts==before&&errors==1&&!s_connect_timer);
 puts("PASS: LoRa Companion shared card, pairing/progress/linked layouts, orientations/themes and failed timer prevents connect");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/waves/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(UI/"components/waves/waves_ui.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
