#!/usr/bin/env python3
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

"""Exercise the Deep sleep screen with native LVGL after test_keyboard_ui.py."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
base = Path(sys.argv[1]).resolve()
stubs = base / "sleep-stubs"
stubs.mkdir(parents=True, exist_ok=True)
notice = (UI / "screens/settings/battery_settings_ui.c").read_text().split("#include", 1)[0]
for name in ("power_sleep.h", "led_control.h", "tos_config.h", "ui_chrome.h",
             "ui_manager.h", "ui_metrics.h", "ui_semantic.h", "ui_theme.h"):
    (stubs / name).write_text(notice + "#pragma once\n")
(stubs / "esp_log.h").write_text(notice + """
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
""")
code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 22
#define ESP_OK 0
#define SCREEN_SETTINGS 1
#define INPUT_ACTION_PRESS 1
#define INPUT_BTN_BACK 1
#define INPUT_BTN_OK 2
typedef struct {int action,button;} input_event_t;
typedef struct {bool is_pending;unsigned remaining_seconds;const char *reason;int error;} power_sleep_status_t;
static power_sleep_status_t status={false,30,"Unplug USB power",0};
static struct {lv_color_t screen_base,bg_secondary,border_accent,text_main,text_secondary;} current_theme;
static void led_signal_info(void){}
static void led_signal_error(void){}
static const char *esp_err_to_name(int error){(void)error;return "ESP_ERR_INVALID_STATE";}
static power_sleep_status_t power_sleep_get_status(void){return status;}
static void power_sleep_request_deep(bool request){status.is_pending=request;}
static int ui_screen_w(void){return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void){return lv_display_get_vertical_resolution(NULL);}
static void ui_chrome_header(lv_obj_t *root,const char *title,const char *icon){(void)root;(void)title;(void)icon;}
static void ui_chrome_footer(lv_obj_t *root,const char *text){(void)root;(void)text;}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx){(void)cb;(void)ctx;}
static void clear_slot(lv_event_t *e){lv_obj_t **slot=lv_event_get_user_data(e);if(*slot==lv_event_get_target(e))*slot=NULL;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root){*slot=root;lv_obj_add_event_cb(root,clear_slot,LV_EVENT_DELETE,slot);lv_screen_load(root);}
void ui_deep_sleep_close(void);
static void ui_switch_screen(int screen){assert(screen==SCREEN_SETTINGS);ui_deep_sleep_close();}

#include "deep_sleep_ui.c"

static void flush(lv_display_t *d,const lv_area_t*a,uint8_t*b){(void)a;(void)b;lv_display_flush_ready(d);}
int main(void){
 lv_init();lv_display_t*d=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int wide=0;wide<2;wide++){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  for(int theme=0;theme<2;theme++){
   current_theme.text_main=lv_color_hex(theme?0x101010:0xffffff);
   current_theme.screen_base=lv_color_hex(theme?0xffffff:0x101010);
   ui_deep_sleep_open();assert(status.is_pending && s_timer);
   const char*reasons[]={"Unplug USB power","Active power lease; stop running functions","C5 busy: stop Wi-Fi / Bluetooth","Peripheral busy; close active function","Input or power changed during entry","SD unmount failed"};
   for(unsigned i=0;i<sizeof(reasons)/sizeof(*reasons);i++){
    status.reason=reasons[i];status.error=1;status.is_pending=false;refresh(NULL);lv_obj_update_layout(s_screen);
    lv_obj_t*labels[]={s_state,s_reason,s_hint};
    for(unsigned j=0;j<3;j++){
     lv_area_t a;lv_obj_get_coords(labels[j],&a);
     if(a.y2>=ui_screen_h()-UI_CHROME_FOOTER_H)fprintf(stderr,"overflow %d %s y=%d\n",wide,lv_label_get_text(labels[j]),a.y2);
     assert(a.x1>=0 && a.x2<ui_screen_w() && a.y1>=UI_CHROME_HEADER_H && a.y2<ui_screen_h()-UI_CHROME_FOOTER_H);
    }
    assert(lv_color_eq(lv_obj_get_style_text_color(s_reason,0),current_theme.text_main));
   }
   input_event_t event={INPUT_ACTION_PRESS,INPUT_BTN_OK};handle_input(&event,NULL);assert(status.is_pending);
   event.button=INPUT_BTN_BACK;handle_input(&event,NULL);assert(!status.is_pending && !s_timer);
   ui_deep_sleep_close();lv_screen_load(lv_obj_create(NULL));lv_obj_delete(s_screen);assert(!s_screen);
  }
 }
 puts("PASS: deep sleep screen both orientations/themes, blockers, retry, BACK and repeated close");
}
"""

test = base / "sleep_layout_test.c"
test.write_text(notice + code)
subprocess.run([
    "cc", "-std=gnu11", "-g", "-fsanitize=undefined", "-DLV_CONF_INCLUDE_SIMPLE",
    "-DLV_KCONFIG_IGNORE", str(test), "-I" + str(stubs), "-I" + str(base),
    "-I" + str(UI / "screens/settings/include"), "-I" + str(UI / "screens/settings"),
    "-I" + str(ROOT / "firmware_p4/components/Drivers/bq25896/include"),
    "-I" + str(ROOT / "firmware_p4/managed_components/lvgl__lvgl"),
    str(base / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(base / "sleep_layout_test"),
], check=True)
subprocess.run([str(base / "sleep_layout_test")], check=True, timeout=15)
