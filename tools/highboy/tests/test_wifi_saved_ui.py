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

"""Exercise the complete Connect Wi-Fi screen with host LVGL and controlled radio results."""
from pathlib import Path
import os
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'saved-wifi'
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/'screens/connect_wifi/connect_wifi_ui.c').read_text().split('#include',1)[0]
for name in ('st7789.h','keyboard_ui.h','menu_component_ui.h','msgbox_ui.h','ui_chrome.h',
             'ui_manager.h','ui_metrics.h','ui_theme.h','waves_ui.h','wifi_service.h','wifi_live_scan_ui.h',
             'sys_prio.h','led_control.h','freertos/FreeRTOS.h','freertos/task.h','esp_log.h'):
 p=WORK/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(NOTICE+'#pragma once\n')
(WORK/'esp_attr.h').write_text(NOTICE+'#define EXT_RAM_BSS_ATTR\n')
CODE=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include "lvgl.h"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
static const char *esp_err_to_name(int err){(void)err;return "Error";}
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define UI_CHROME_HEADER_H 40
#define UI_CHROME_FOOTER_H 24
#define SCREEN_CONNECT_WIFI 1
#define SCREEN_WIFI_MENU 2
#define KEYBOARD_PASSWORD 1
#define SPI_WIFI_BAND_DUAL 0
#define WIFI_AUTH_OPEN 0
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT};
enum {INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_BACK,INPUT_BTN_LEFT,INPUT_BTN_RIGHT,INPUT_BTN_OK};
typedef int esp_err_t,portMUX_TYPE;
typedef struct {int action,button;} input_event_t;
typedef struct {lv_obj_t *root;} menu_component_t;
typedef struct {char ssid[33];int8_t rssi;uint8_t authmode,primary;} wifi_ap_record_t;
typedef struct {int error;uint16_t count;} wifi_live_scan_status_t;
typedef struct {const char *title,*initial;int max_chars,min_chars,mode;} keyboard_config_t;
static struct {lv_color_t screen_base,bg_primary,bg_secondary,text_main,text_secondary,border_accent,border_inactive;} current_theme;
static int current_screen=SCREEN_CONNECT_WIFI,connect_error,keyboards,messages;
static bool connected,received_null,fail_timer;
static lv_obj_t *scan_screen;
static void (*scan_callback)(void*),(*task_fn)(void*),(*keyboard_cb)(const char*,void*),(*message_cb)(bool);
void ui_connect_wifi_close(void);
static int ui_screen_w(void) {return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void) {return lv_display_get_vertical_resolution(NULL);}
static void ui_async_call(void (*cb)(void*),void *arg){cb(arg);}
static int ui_current_screen(void) {return current_screen;}
static void ui_switch_screen(int screen) {ui_connect_wifi_close();current_screen=screen;}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t*,void*),void *ctx) {(void)cb;(void)ctx;}
static void clear_slot(lv_event_t *ev) {lv_obj_t **slot=lv_event_get_user_data(ev);if(*slot==lv_event_get_target(ev))*slot=NULL;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root) {lv_obj_add_event_cb(root,clear_slot,LV_EVENT_DELETE,slot);lv_screen_load(root);}
static void led_signal_info(void) {} static void led_signal_warning(void) {} static void led_signal_error(void) {}
static void ui_chrome_header(lv_obj_t *root,const char *title,const char *icon) {
 (void)icon;lv_obj_t *label=lv_label_create(root);lv_label_set_text(label,title);lv_obj_set_style_text_color(label,current_theme.text_main,0);
}
static lv_obj_t *ui_chrome_footer(lv_obj_t *root,const char *text) {
 lv_obj_t *footer=lv_obj_create(root);lv_obj_set_size(footer,lv_pct(100),UI_CHROME_FOOTER_H);
 lv_obj_align(footer,LV_ALIGN_BOTTOM_MID,0,0);lv_obj_set_style_pad_all(footer,0,0);
 lv_obj_t *label=lv_label_create(footer);lv_obj_set_width(label,ui_screen_w()-12);
 lv_label_set_long_mode(label,LV_LABEL_LONG_SCROLL_CIRCULAR);lv_label_set_text(label,text);return footer;
}
static void ui_chrome_footer_set_text(lv_obj_t *footer,const char *text) {lv_label_set_text(lv_obj_get_child(footer,0),text);}
static void waves_create(lv_obj_t *root,lv_align_t align,int x,int y,const char *text,const char *icon) {(void)root;(void)align;(void)x;(void)y;(void)text;(void)icon;}
static menu_component_t menu_component_create(lv_obj_t *root,const char *title,const char *icon) {ui_chrome_header(root,title,icon);return (menu_component_t){root};}
static void menu_component_add_item(menu_component_t *menu,const char *icon,const char *text) {(void)icon;lv_obj_t *label=lv_label_create(menu->root);lv_label_set_text(label,text);}
static void menu_component_next(menu_component_t *menu) {(void)menu;}
static void menu_component_prev(menu_component_t *menu) {(void)menu;}
static void keyboard_open_config(const keyboard_config_t *cfg,void (*cb)(const char*,void*),void *ctx) {
 assert(cfg->initial==NULL && cfg->mode==KEYBOARD_PASSWORD && !ctx);keyboards++;keyboard_cb=cb;
}
static void msgbox_open(const char *icon,const char *msg,const char *yes,const char *no,void (*cb)(bool)) {
 (void)icon;(void)msg;(void)yes;(void)no;messages++;message_cb=cb;
}
static int wifi_service_connect_to_ap(const char *ssid,const char *password) {assert(!strcmp(ssid,"Home"));received_null=password==NULL;return connect_error;}
static const char *wifi_service_get_connected_ssid(void) {return connected ? "Home" : NULL;}
static int wifi_service_get_ip(int interface,uint8_t *ip) {assert(!interface);memcpy(ip,(uint8_t[]){10,0,0,2},4);return ESP_OK;}
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core) {
 (void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;task_fn=fn;return pdPASS;
}
static void vTaskDelay(int ms) {(void)ms;}
static void vTaskDelete(void *task) {assert(!task);}
static void (*selected_cb)(const wifi_ap_record_t*,void*);
static bool join_busy;
static int wifi_live_scan_ui_open(uint8_t band,void (*cb)(void*),void *ctx) {
 assert(!band&&!ctx);scan_callback=cb;scan_screen=lv_obj_create(NULL);lv_screen_load(scan_screen);return ESP_OK;
}
static void wifi_live_scan_ui_close(void){selected_cb=NULL;join_busy=false;}
static void wifi_live_scan_ui_set_connect_action(void (*cb)(const wifi_ap_record_t*,void*),void *ctx){assert(!ctx);selected_cb=cb;}
static void wifi_live_scan_ui_set_connecting(bool busy){join_busy=busy;}
static lv_timer_t *test_timer_create(lv_timer_cb_t cb,uint32_t period,void *data) {return fail_timer?NULL:lv_timer_create(cb,period,data);}
#define lv_timer_create test_timer_create
#include "SCREEN_SOURCE"
#undef lv_timer_create
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *data) {(void)area;(void)data;lv_display_flush_ready(display);}
static void select_home(void) {
 wifi_ap_record_t ap={.authmode=3};strcpy(ap.ssid,"Home");assert(selected_cb);selected_cb(&ap,NULL);
}
static void close_screen(void) {
 ui_connect_wifi_close();assert(!s_connect_timer);if(scan_screen){lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(scan_screen);scan_screen=NULL;}
}
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
 current_screen=SCREEN_CONNECT_WIFI;connect_error=ESP_ERR_NOT_FOUND;
 ui_connect_wifi_open();assert(s_connect_timer&&selected_cb);
 select_home();assert(connection_busy()&&join_busy&&!keyboards);
 task_fn(NULL);connect_done_cb(NULL);assert(keyboards==1&&!join_busy);
 connect_error=ESP_OK;connected=true;keyboard_cb("known-password",NULL);task_fn(NULL);connect_done_cb(NULL);assert(messages==1&&!join_busy);
 select_home();task_fn(NULL);connect_done_cb(NULL);assert(received_null&&keyboards==1);
 select_home();ui_connect_wifi_close();task_fn(NULL);assert(s_connect_state==CONNECT_STATE_IDLE);close_screen();
 current_screen=SCREEN_CONNECT_WIFI;fail_timer=true;ui_connect_wifi_open();assert(!s_connect_timer&&current_screen==SCREEN_WIFI_MENU);fail_timer=false;
 current_screen=SCREEN_CONNECT_WIFI;ui_connect_wifi_open();select_home();ui_connect_wifi_close();
 ui_connect_wifi_open();assert(current_screen==SCREEN_WIFI_MENU);task_fn(NULL);close_screen();
 puts("PASS: saved/missing credentials, password submission, drain callback, cancelled worker, timer failure and rapid reentry");
}
'''
source=CODE.replace('SCREEN_SOURCE',str(UI/'screens/connect_wifi/connect_wifi_ui.c')).replace('SCROLL_SOURCE',str(UI/'components/scroll/ui_scroll.c'))
(WORK/'test.c').write_text(NOTICE+source)
args=[os.environ.get('CC','cc'),'-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',
      '-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(WORK),'-I'+str(BASE),
      '-I'+str(UI/'include'),'-I'+str(UI/'screens/connect_wifi/include'),'-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),
      str(WORK/'test.c'),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(args,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
