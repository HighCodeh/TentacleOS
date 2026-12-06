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

"""Exercise Bluetooth picker lifecycle with real LVGL and deferred radio workers."""
from pathlib import Path
import re
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'connect-bt'
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/'screens/connect_bluetooth/connect_bt_ui.c').read_text()
NOTICE=source.split('#include',1)[0]
code=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#define EXT_RAM_BSS_ATTR
#define ESP_LOGE(tag,...) ((void)(tag))
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 0x107
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define NOTIFY_INFO 0
#define NOTIFY_WARNING 1
#define UI_FB_READ 0
#define SCREEN_CONNECTION_SETTINGS 1
#define SCREEN_CONNECT_BLUETOOTH 2
typedef int esp_err_t;
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT};
enum {INPUT_BTN_BACK,INPUT_BTN_RIGHT,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_OK};
typedef struct {int button,action;} input_event_t;
typedef struct {lv_obj_t *items_cont;int count,selected;} menu_component_t;
typedef struct {char name[32];uint8_t addr[6],addr_type;int rssi;} bluetooth_service_scan_result_t;
static bluetooth_service_scan_result_t result={.name="A Bluetooth device",.rssi=-60};
static void (*worker)(void *);
static unsigned tasks,scans,releases,notices,connects,delays;
static int navigation;
static bool fail_root,fail_timer,fail_task,scanner_active;
void ui_connect_bt_close(void);
static void vTaskDelay(unsigned t) {(void)t;++delays;}
static void vTaskDelete(void *p) {(void)p;}
static int xTaskCreatePinnedToCore(void (*cb)(void *),const char *n,int stack,void *a,int p,void *h,int core) {(void)n;(void)stack;(void)a;(void)p;(void)h;(void)core;if(fail_task)return 0;assert(!worker);worker=cb;++tasks;return pdPASS;}
static bool ble_scanner_start(void) {++scans;return true;}
static bool ble_scanner_is_scanning(void) {return scanner_active;}
static bluetooth_service_scan_result_t *ble_scanner_get_results(uint16_t *count) {*count=1;return &result;}
static void ble_scanner_free_results(void) {assert(!scanner_active);++releases;}
static int bluetooth_service_get_connected_count(void) {return connects;}
static esp_err_t bluetooth_service_connect(const uint8_t *addr,int type,void *p) {(void)addr;(void)type;(void)p;++connects;return ESP_OK;}
static void notify(int type,const char *text) {(void)type;(void)text;++notices;}
static void ui_feedback(int n) {(void)n;}
static void ui_switch_screen(int n) {navigation=n;ui_connect_bt_close();}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t*,void*),void*p) {(void)cb;(void)p;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root) {*slot=root;lv_screen_load(root);}
static lv_obj_t *ui_chrome_screen_create(void) {return fail_root?NULL:lv_obj_create(NULL);}
static menu_component_t menu_component_create(lv_obj_t *root,const char *title,const char *icon) {(void)title;(void)icon;return (menu_component_t){.items_cont=lv_obj_create(root)};}
static lv_obj_t *menu_component_add_item(menu_component_t *m,const char *icon,const char *title) {(void)icon;++m->count;lv_obj_t *l=lv_label_create(m->items_cont);lv_label_set_text(l,title);return l;}
static void menu_component_set_hint(menu_component_t *m,const char *h) {(void)m;(void)h;}
static void menu_component_prev(menu_component_t *m) {if(m->selected)--m->selected;}
static void menu_component_next(menu_component_t *m) {if(m->selected+1<m->count)++m->selected;}
static int menu_component_get_selected(menu_component_t *m) {return m->selected;}
static lv_timer_t *timer_create(lv_timer_cb_t cb,uint32_t period,void *data) {return fail_timer?NULL:lv_timer_create(cb,period,data);}
#define lv_timer_create timer_create
"""
code+=re.sub(r'^#include[^\n]*\n','',source,flags=re.M)
code+=r"""
static void finish(void) {assert(worker);void (*cb)(void*)=worker;worker=NULL;cb(NULL);}
static void leave(void) {ui_connect_bt_close();if(s_screen){lv_obj_t *old=s_screen;lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);}assert(!s_refresh_timer);}
int main(void) {
 lv_init();lv_display_create(240,320);
 fail_root=true;ui_connect_bt_open();assert(!tasks&&!worker&&navigation==SCREEN_CONNECTION_SETTINGS);fail_root=false;
 fail_timer=true;ui_connect_bt_open();assert(!tasks&&!worker&&!s_refresh_timer);leave();fail_timer=false;
 ui_connect_bt_open();assert(tasks==1&&worker&&s_refresh_timer);finish();result_tick(NULL);assert(s_state==BT_READY&&s_count==1&&releases==1);
 input_event_t ok={INPUT_BTN_OK,INPUT_ACTION_PRESS};connect_bt_input(&ok,NULL);assert(worker);finish();result_tick(NULL);assert(connects==1);leave();assert(connects==1);
 ui_connect_bt_open();assert(worker);unsigned prior=notices;ui_connect_bt_close();ui_connect_bt_open();assert(tasks==3);finish();result_tick(NULL);assert(s_state==BT_SCAN_FAILED&&notices==prior&&!worker);
 input_event_t rescan={INPUT_BTN_RIGHT,INPUT_ACTION_PRESS};connect_bt_input(&rescan,NULL);assert(worker);scanner_active=true;finish();assert(releases==1);scanner_active=false;result_tick(NULL);assert(s_state==BT_SCAN_FAILED);
 fail_task=true;connect_bt_input(&rescan,NULL);assert(!worker&&!s_is_result_pending&&!s_is_worker_busy);fail_task=false;leave();
 ui_connect_bt_open();assert(worker);lv_obj_t *old=s_screen;lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);assert(!s_refresh_timer&&!s_screen);finish();assert(!worker);ui_connect_bt_open();result_tick(NULL);assert(s_state==BT_SCAN_FAILED);leave();
 puts("PASS: picker creation failures, deferred scan/connect, close/delete, stale completion rejection, scanner timeout retains active buffers, existing connection preserved");
}
"""
(WORK/'test.c').write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(BASE),'-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(WORK/'test.c'),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
