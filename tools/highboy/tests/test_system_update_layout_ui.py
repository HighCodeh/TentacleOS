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

"""System update screen layout and ownership; OTA worker is mocked."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"system-update-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/settings/system_update_ui.c").read_text()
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
#include "ota_online.h"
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

#define NOTIFY_WARNING 1
#define SCREEN_SETTINGS_DEV 1
#define OTA_UPDATE_PATH "/sdcard/update/a-very-long-firmware-update-filename.bin"
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
typedef int portMUX_TYPE;
typedef struct {int ignored;} input_event_t;
static int errors,workers;
static bool fail_timer;
static void update_input(const input_event_t *e,void *c) {(void)e;(void)c;}
static void ui_input_set_screen_handler(void (*f)(const input_event_t *,void *),void *c) {(void)f;(void)c;}
static void ui_screen_load(lv_obj_t *root) {lv_screen_load(root);}
static const char *ota_get_current_version(void) {return "v1.5.0-with-a-long-build-description";}
static ota_online_snapshot_t snapshot;
void ota_online_get(ota_online_snapshot_t *out){*out=snapshot;}
void ota_online_cancel(void){}
void ota_online_load_server(char *out,size_t size){snprintf(out,size,"192.168.0.2:8080");}
static void keyboard_close(void){}
static void action_clicked(lv_event_t *event){(void)event;}
static void ui_switch_screen(int screen) {(void)screen;}
static void notify(int type,const char *text) {(void)type;(void)text;++errors;}
static lv_timer_t *create_timer(lv_timer_cb_t cb,uint32_t ms,void *data) {return fail_timer?NULL:lv_timer_create(cb,ms,data);}
#define lv_timer_create create_timer
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""
code+=source[source.index('#define UPDATE_REFRESH_MS'):source.index('static void refresh(')]
for signature in ('static lv_obj_t *label(', 'static void refresh(', 'void ui_system_update_close(', 'static void screen_deleted(', 'void ui_system_update_open('):code+=function(signature)
code+=r"""
#undef lv_timer_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  ui_system_update_open();assert(s_screen&&s_timer);
  for(int state=0;state<OTA_ONLINE_STATE_COUNT;state++) {
   snapshot.state=state;snapshot.percent=50;snapshot.total=8192;
   snapshot.is_busy=state==OTA_ONLINE_DOWNLOADING;s_show_snapshot=true;
   snprintf(snapshot.message,sizeof(snapshot.message),"A long update status message with enough detail to require several lines");
   refresh(s_timer);lv_obj_update_layout(s_screen);
   assert(lv_bar_get_value(s_bar)==50);
   assert(lv_obj_has_flag(s_bar,LV_OBJ_FLAG_HIDDEN)==!snapshot.is_busy);
   assert(!strcmp(lv_label_get_text(s_status),snapshot.message));
  }
  for(unsigned i=2;i<lv_obj_get_child_count(s_screen);++i){lv_area_t area;lv_obj_get_coords(lv_obj_get_child(s_screen,i),&area);assert(area.x1>=0&&area.x2<ui_screen_w()&&area.y1>=UI_CHROME_HEADER_H&&area.y2<ui_screen_h()-UI_CHROME_FOOTER_H);}
  ui_system_update_close();ui_system_update_close();assert(!s_timer);
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);assert(!s_screen&&!s_status&&!s_bar);
 }
 fail_timer=true;int before=workers;ui_system_update_open();assert(!s_screen&&!s_timer&&workers==before&&errors>0);
 puts("PASS: update display bounds, themes/orientations, close and no worker on timer failure");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (ROOT/"firmware_p4/components/Service/ota/include",WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
