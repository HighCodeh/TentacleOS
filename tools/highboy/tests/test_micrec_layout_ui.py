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

"""Recorder progress surface, allocation failures and teardown with real LVGL."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"micrec-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/audio/micrec_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
(WORK/"esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
(WORK/"assets_manager.h").write_text(NOTICE+'#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p){(void)p;return NULL;}\n')
def function(signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdatomic.h>
#include "mic_recording_buffer.h"
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "control_skin_ui.h"
#include "ui_semantic.h"
#include "esp_log.h"
ui_theme_t current_theme;
static const char *TAG="TEST";
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h){(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
#define EXT_RAM_BSS_ATTR
typedef struct {lv_obj_t *items_cont;} menu_component_t;
#define NOTIFY_WARNING 1
static unsigned warnings,allocations,fail_at,retired;
struct mic_recording_buffer { int unused; };
void mic_recording_buffer_retire(mic_recording_buffer_t *buffer){if(buffer)++retired;}
static bool fails(void){return ++allocations==fail_at;}
static void notify(int level,const char *text){(void)level;(void)text;++warnings;}
static void scope_redraw(void){}
static lv_obj_t *object(lv_obj_t *p){return fails()?NULL:lv_obj_create(p);}
static lv_obj_t *label(lv_obj_t *p){return fails()?NULL:lv_label_create(p);}
static lv_obj_t *line(lv_obj_t *p){return fails()?NULL:lv_line_create(p);}
static lv_obj_t *card(lv_obj_t *p,int w,int h){return fails()?NULL:control_skin_card_create(p,w,h);}
static lv_obj_t *bar(lv_obj_t *p){return fails()?NULL:control_skin_progress_create(p);}
static lv_timer_t *timer(lv_timer_cb_t cb,uint32_t ms,void *u){return fails()?NULL:lv_timer_create(cb,ms,u);}
#define lv_obj_create object
#define lv_label_create label
#define lv_line_create line
#define control_skin_card_create card
#define control_skin_progress_create bar
#define lv_timer_create timer
'''
code+=source[source.index("#define STATUS_HEIGHT"):source.index("static bool ensure_buffer(")]
for signature in ("static void layout_status(","static void fmt_mmss(","static void overlay_hide_cb(","static void overlay_tick(","static bool overlay_show(","void ui_micrec_close("):
 code+=function(signature)
code+=r'''
#undef lv_obj_create
#undef lv_label_create
#undef lv_line_create
#undef control_skin_card_create
#undef control_skin_progress_create
#undef lv_timer_create
int main(void){
 lv_init();lv_display_t *d=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide)for(int light=0;light<2;++light){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.bg_item_top=lv_color_hex(light?0xdddddd:0x222222),.border_accent=lv_color_hex(0x008888)};
  for(unsigned failure=0;failure<=10;++failure){
   s_screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(s_screen,0,0);lv_screen_load(s_screen);
   s_menu.items_cont=lv_obj_create(s_screen);lv_obj_set_pos(s_menu.items_cont,0,UI_CHROME_HEADER_H);
   s_status_lbl=lv_label_create(s_screen);lv_obj_set_height(s_status_lbl,STATUS_HEIGHT);
   lv_obj_align(s_status_lbl,LV_ALIGN_BOTTOM_MID,0,-STATUS_MARGIN-UI_CHROME_FOOTER_H);
   layout_status(NULL);lv_obj_update_layout(s_screen);
   lv_area_t list,status;lv_obj_get_coords(s_menu.items_cont,&list);lv_obj_get_coords(s_status_lbl,&status);
   assert(list.y2<status.y1&&status.y2<(wide?240:320)-UI_CHROME_FOOTER_H);
   allocations=0;fail_at=failure;unsigned before=warnings;
   bool ok=overlay_show("RECORDING WITH LONG LABEL",5000,OV_VU);
   if(failure){assert(!ok&&!s_ov&&!s_ov_timer&&!s_ov_bar&&warnings==before+1);}
   else{
    assert(ok&&s_ov&&s_ov_timer);lv_obj_update_layout(s_screen);
    lv_obj_t *box=lv_obj_get_child(s_ov,0);lv_area_t b,a;lv_obj_get_coords(box,&b);
    assert(b.x1>=0&&b.x2<(wide?320:240)&&b.y1>=0&&b.y2<(wide?240:320));
    lv_obj_get_coords(s_ov_bar,&a);assert(a.y2<b.y2&&a.x1>=b.x1&&a.x2<=b.x2);
    assert(lv_label_get_long_mode(s_ov_state)==LV_LABEL_LONG_DOT);
    s_op_done=true;overlay_tick(s_ov_timer);assert(!s_ov_timer&&s_hide_timer);
    assert(overlay_show("PLAYING",5000,OV_TIME)&&!s_hide_timer&&s_ov_timer);
   }
   struct mic_recording_buffer recording={0};s_recording_buffer=&recording;
   unsigned retired_before=retired;
   ui_micrec_close();ui_micrec_close();assert(retired==retired_before+1&&!s_recording_buffer);assert(!s_ov_timer&&!s_hide_timer&&!s_status_timer&&!s_ov&&s_stop_req);
   lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);s_screen=NULL;
  }
 }
 puts("PASS: recorder shared progress, themes/orientations, every UI allocation failure, timer failure, reuse and repeated close");
}
'''
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (ROOT/"firmware_p4/components/Service/media_player/include",WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):
 command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
