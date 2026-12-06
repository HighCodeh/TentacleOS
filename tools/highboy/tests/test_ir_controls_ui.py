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

"""Exercise IR controls geometry and shared feedback with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "ir-controls"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/infrared/ir_controller_ui.c").read_text()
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
#include "esp_log.h"
static const char *TAG="TEST";
ui_theme_t current_theme;
enum {IR_DEV_TV,IR_DEV_SOUND,IR_DEV_AC};
static bool fail_timer;
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index("#define MAX_BTNS"):source.index("static ir_device_t s_device")]
code+=r"""
static lv_obj_t *s_screen,*s_keypad,*s_btn_objs[MAX_BTNS],*s_ac_rows[AC_FIELD_COUNT],*s_ac_vals[AC_FIELD_COUNT];
static int s_focus,s_ac_sel;
static bool s_is_ac;
static lv_timer_t *s_flash_timer, *s_send_timer;
static unsigned s_screen_generation;
static bool s_uni_loaded;
static int s_uni;
static void ir_file_free(int *file) {*file=0;}
static void ac_update_values(void) {
 for(int i=0;i<AC_FIELD_COUNT;++i) lv_label_set_text(s_ac_vals[i],"A very long manufacturer name");
}
"""
for signature in ("static void apply_focus_style(","static void ac_apply_row_style(","static void flash_restore_cb(","static void flash_focus(","static lv_obj_t *ac_make_row(","static bool build_ac_panel(","static void ac_flash(","static lv_obj_t *make_button(","void ui_ir_controller_close(","static void screen_deleted("):
    code+=function(signature)
code+=r"""
#undef lv_timer_create
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void descendants(lv_obj_t *p) {
 lv_area_t b;lv_obj_get_coords(p,&b);
 for(unsigned i=0;i<lv_obj_get_child_count(p);++i) {
  lv_obj_t *o=lv_obj_get_child(p,i);if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))continue;
  lv_area_t a;lv_obj_get_coords(o,&a);
  if(a.x1<b.x1||a.x2>b.x2||a.y1<b.y1||a.y2>b.y2) fprintf(stderr,"child %d,%d..%d,%d parent %d,%d..%d,%d\n",a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
  assert(a.x1>=b.x1 && a.x2<=b.x2 && a.y1>=b.y1 && a.y2<=b.y2);descendants(o);
 }
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) for(int device=0;device<3;++device) {
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);s_keypad=lv_obj_create(s_screen);
  lv_obj_set_size(s_keypad,KEYPAD_W,KEYPAD_H);lv_obj_set_style_pad_all(s_keypad,0,0);lv_obj_set_style_border_width(s_keypad,0,0);ui_scroll_vertical(s_keypad);
  s_is_ac=device==IR_DEV_AC;
  if(s_is_ac) {assert(build_ac_panel());lv_obj_update_layout(s_screen);descendants(s_keypad);}
  else {
   for(int i=0;i<LAYOUTS[device].count;++i) {s_btn_objs[i]=make_button(&LAYOUTS[device].btns[i]);assert(s_btn_objs[i]);}
   lv_obj_update_layout(s_screen);for(int i=0;i<LAYOUTS[device].count;++i)descendants(s_btn_objs[i]);
  }
  fail_timer=true;if(s_is_ac)ac_flash();else flash_focus();assert(s_flash_timer==NULL);
  fail_timer=false;if(s_is_ac)ac_flash();else flash_focus();assert(s_flash_timer);
  lv_timer_t *timer=s_flash_timer;flash_restore_cb(timer);lv_timer_delete(timer);assert(!s_flash_timer);
  s_flash_timer=lv_timer_create(flash_restore_cb,1000,NULL);
  s_send_timer=lv_timer_create(flash_restore_cb,1000,NULL);s_uni=1;s_uni_loaded=true;
  unsigned generation=s_screen_generation;ui_ir_controller_close();
  assert(!s_flash_timer&&!s_send_timer&&!s_uni&&!s_uni_loaded);
  assert(s_screen_generation==generation+1);ui_ir_controller_close();
  lv_obj_add_event_cb(s_screen,screen_deleted,LV_EVENT_DELETE,NULL);
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
  assert(!s_screen&&!s_keypad);
 }
 puts("PASS: IR key labels, shared AC rows, long brand values, feedback/timer failure, orientations/themes");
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
