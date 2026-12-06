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

"""Muse shared chrome, confirmation and allocation lifecycle."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"muse-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/apps/muse_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
(WORK/"esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
def function(signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include "src/misc/cache/instance/lv_image_cache.h"
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
lv_color_t ui_theme_get_accent(void) {return current_theme.border_accent;}

#define EXT_RAM_BSS_ATTR

lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""

code+=r"""
#include "hb_muse_p4_service.h"
#include "hb_muse_app.h"
#include "muse_pixel.h"
#define ESP_OK 0
#define NOTIFY_WARNING 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_free free
#define SCREEN_GAMES_MENU 1
typedef struct {int button,action;} input_event_t;
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT};
enum {INPUT_ACTION_PRESS,INPUT_ACTION_RELEASE,INPUT_ACTION_REPEAT};
static bool fail_timer,fail_memory,held,modal,default_confirm;
static unsigned starts,notices,keys;
static void (*confirmation)(bool);
static hb_muse_p4_view_t snapshot;
static void *pixels_alloc(size_t n,size_t sz,int caps) {(void)caps;return fail_memory?NULL:calloc(n,sz);}
#define heap_caps_calloc pixels_alloc
static void notify(int type,const char *text) {(void)type;(void)text;++notices;}
static void power_policy_set_display_hold(lv_obj_t *o,bool value) {(void)o;held=value;}
static void ui_switch_screen(int n) {(void)n;}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *p) {(void)cb;(void)p;}
static void ui_screen_load(lv_obj_t *screen) {lv_screen_load(screen);}
void ui_chrome_footer_set_text(lv_obj_t *footer,const char *text) {(void)footer;(void)text;}
static lv_timer_t *timer_create(lv_timer_cb_t cb,uint32_t period,void *p) {return fail_timer?NULL:lv_timer_create(cb,period,p);}
#define lv_timer_create timer_create
esp_err_t hb_muse_p4_start(hb_muse_p4_operation_t op) {(void)op;++starts;return 0;}
void hb_muse_p4_stop(void) {}
void hb_muse_p4_key(bool pressed) {(void)pressed;++keys;}
void hb_muse_p4_view(hb_muse_p4_view_t *out) {*out=snapshot;}
bool hb_muse_p4_is_active(void) {return false;}
void muse_pixel_render(const muse_pose_t *pose) {(void)pose;}
void muse_pixel_set_size(int n) {(void)n;}
void muse_pixel_scale(uint16_t *p,int stride,int x0,int x1,int y0,int y1) {(void)p;(void)stride;(void)x0;(void)x1;(void)y0;(void)y1;}
static void msgbox_open_ex(const char *i,const char *m,const char *yes,const char *no,void (*cb)(bool),bool selected) {(void)i;(void)yes;(void)no;assert(strstr(m,"microphone")||strstr(m,"Voice"));modal=true;default_confirm=selected;confirmation=cb;}
static void msgbox_close(void) {modal=false;}
static bool msgbox_is_open(void) {return modal;}
"""
code+='\n'.join(line for line in source.splitlines() if not line.startswith('#include'))
code+=r"""
static void dispose(void) {
 lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_screen&&!s_pixels&&!s_timer&&!held);
}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_muse_open();assert(s_timer&&held&&s_pixels);lv_obj_update_layout(s_screen);
  lv_area_t status,detail,reply;lv_obj_get_coords(s_status,&status);lv_obj_get_coords(s_detail,&detail);
  assert(status.y2<detail.y1&&detail.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
  memset(&snapshot,0,sizeof snapshot);strcpy(snapshot.reply,"Long text reply\nwith several lines\nand enough content\nto scroll\nwithout moving chrome.");
  tick(s_timer);lv_obj_update_layout(s_screen);lv_obj_get_coords(s_reply_box,&reply);assert(reply.y1>=UI_CHROME_HEADER_H+REPLY_AVATAR_H&&reply.y2<status.y1);
  assert(lv_color_eq(lv_obj_get_style_text_color(s_reply,0),current_theme.text_main));
  unsigned before=starts;confirm(HB_MUSE_P4_CHAT);assert(modal&&!default_confirm&&starts==before);modal=false;confirmation(false);assert(starts==before);
  confirm(HB_MUSE_P4_CHAT);modal=false;confirmation(true);assert(starts==before+1);
  confirm(HB_MUSE_P4_SETUP);ui_muse_stop();assert(!modal&&!s_timer&&!held);confirmation(true);assert(starts==before+1);dispose();
  fail_timer=true;ui_muse_open();assert(!s_timer&&!held);before=starts;confirm(HB_MUSE_P4_CHAT);assert(starts==before);dispose();fail_timer=false;
  fail_memory=true;ui_muse_open();assert(!s_timer&&!s_pixels&&!held);dispose();fail_memory=false;
 }
 puts("PASS: Muse shared chrome/card, themed text, portrait/landscape bounds, cancel-first confirmation, close and allocation failure");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl",ROOT/"firmware_p4/components/Service/muse",ROOT/"firmware_p4/components/Service/muse_port/p4_app",ROOT/"firmware_p4/components/Service/muse_port/official"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
