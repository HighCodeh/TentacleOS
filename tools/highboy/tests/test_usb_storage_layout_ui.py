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

"""USB storage common chrome/card and presentation lifecycle."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"usb-storage-layout"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/files/usb_storage_ui.c").read_text()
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
static const char *TAG="TEST";
#define EXT_RAM_BSS_ATTR
typedef int menu_component_t;
lv_obj_t *ui_chrome_screen_create(void) {lv_obj_t *o=lv_obj_create(NULL);lv_obj_set_style_pad_all(o,0,0);lv_obj_set_style_border_width(o,0,0);return o;}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) {(void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o;}
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) {(void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o;}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
"""

code+=r"""
#define ESP_LOGW(tag,...) ((void)(tag))
#define NOTIFY_WARNING 1
#define SCREEN_FILES 1
#define USB_MSC_ACTIVE 1
#define SYS_PRIO_SERVICE_HI 1
#define SYS_CORE_RADIO 0
#define pdPASS 1
static bool fail_timer,fail_task;
static unsigned workers,notices;
static int state;
static lv_image_dsc_t icon={.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,.w=32,.h=32,.stride=64}};
static lv_image_dsc_t *assets_get(const char *p) {(void)p;return &icon;}
static void notify(int n,const char *s) {(void)n;(void)s;++notices;}
static int usb_msc_get_state(void) {return state;}
static void ui_switch_screen(int n) {(void)n;}
static void usb_storage_input(void) {}
static void enter_task(void *p) {(void)p;}
static int xTaskCreatePinnedToCore(void (*cb)(void *),const char *name,int stack,void *arg,int prio,void *handle,int core) {(void)cb;(void)name;(void)stack;(void)arg;(void)prio;(void)handle;(void)core;if(fail_task)return 0;++workers;return 1;}
static void refresh_cb(lv_timer_t *t) {(void)t;}
static void ui_input_set_screen_handler(void (*cb)(void),void *p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen) {*slot=screen;lv_screen_load(screen);}
static lv_timer_t *timer_create(lv_timer_cb_t cb,uint32_t period,void *p) {return fail_timer?NULL:lv_timer_create(cb,period,p);}
#define lv_timer_create timer_create
void ui_usb_storage_stop(void);
"""
code+=source[source.index('#define VIEW_W'):source.index('static void request_exit(void);')]
for signature in ('static void set_texts(', 'static void screen_deleted(', 'void ui_usb_storage_open(', 'void ui_usb_storage_stop('):code+=function(signature)
code+=r"""
static void dispose(void) {lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_screen&&!s_timer&&!s_status&&!s_hint);}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
  unsigned before=workers;ui_usb_storage_open();assert(s_timer&&workers==before+1);lv_obj_update_layout(s_screen);
  const char *status[]={"USB stopped; SD unavailable","Ejected on computer?","Not enough memory"};
  const char *hints[]={"BACK returns home.\nRestart to retry the SD card.","OK: exit USB\nBACK: cancel","Eject on computer to finish.\nBACK: manual exit"};
  for(int i=0;i<3;++i) {set_texts(status[i],COL_READY,hints[i]);lv_obj_update_layout(s_screen);lv_area_t a,b;lv_obj_get_coords(s_status,&a);lv_obj_get_coords(s_hint,&b);assert(a.y1>=UI_CHROME_HEADER_H&&a.y2<b.y1&&b.y2<ui_screen_h()-UI_CHROME_FOOTER_H);}
  state=USB_MSC_ACTIVE;ui_usb_storage_stop();assert(!s_timer&&state==USB_MSC_ACTIVE);ui_usb_storage_stop();dispose();state=0;
  fail_timer=true;before=workers;ui_usb_storage_open();assert(!s_timer&&workers==before&&s_task_failed);dispose();fail_timer=false;
  fail_task=true;before=workers;ui_usb_storage_open();assert(s_timer&&workers==before&&s_task_failed);dispose();fail_task=false;
 }
 puts("PASS: USB storage shared card/chrome, long state hints, both orientations/themes, allocation failure before worker and retained USB ownership on UI close");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",UI/"components/button/include",UI/"components/sigwave/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_skin_ui.c"),str(UI/"components/button/control_glyphs.c"),str(UI/"components/scroll/ui_scroll.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
