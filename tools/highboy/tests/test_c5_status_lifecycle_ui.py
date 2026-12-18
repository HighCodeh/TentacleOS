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

"""Verify C5 maintenance completion does not capture navigation or change operation."""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_p4/components/Applications/ui/screens/settings/c5_status_ui.c"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "c5-status-lifecycle"
WORK.mkdir(parents=True, exist_ok=True)
source = SOURCE.read_text()
def function(signature):
    match=re.search(re.escape(signature)+r"[^;{]*\{",source)
    assert match,signature
    start=match.start();end=match.end();depth=1
    while depth:
        depth+=(source[end]=="{")-(source[end]=="}");end+=1
    return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdatomic.h>
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define C5_OP_TASK_STACK 4096
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define C5_RELINK_ATTEMPTS 10
#define C5_RELINK_DELAY_MS 500
#define pdPASS 1
#define pdMS_TO_TICKS(v) (v)
enum {ACT_CONSOLE,ACT_SYNC,ACT_REBOOT,ACT_DOWNLOAD,ACT_COUNT};
enum {SCREEN_C5_STATUS,SCREEN_SETTINGS,SCREEN_C5_CONSOLE};
enum {NOTIFY_SAVED,NOTIFY_WARNING,NOTIFY_INFO,UI_FB_NAV,UI_FB_SELECT};
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE};
enum {INPUT_BTN_BACK,INPUT_BTN_DOWN,INPUT_BTN_UP,INPUT_BTN_OK};
typedef struct {int button,action;} input_event_t;
static struct {int border_accent;} current_theme;
typedef int lv_timer_t;
static lv_timer_t timer;
static lv_timer_t *s_completion_timer=&timer;
static void *s_screen=&timer;
static atomic_bool s_worker_running,s_worker_done,s_cancel_worker;
static esp_err_t s_worker_result;
typedef enum {C5_STATUS_ACTION_SYNC,C5_STATUS_ACTION_REBOOT,C5_STATUS_ACTION_DOWNLOAD,C5_STATUS_ACTION_COUNT} c5_status_action_t;
static esp_err_t start_operation(int operation);
esp_err_t ui_c5_status_run_maintenance(c5_status_action_t action);
static void lv_timer_delete(lv_timer_t *t){assert(t==&timer);}
static bool s_is_busy;
static int s_pending=-1,s_sel;
static int screen=SCREEN_C5_STATUS,switched,notifications,dialogs,starts,last_operation;
static bool alive=true,overlay_ok=true,task_ok=true;
static void *task_arg;
static int ui_current_screen(void) {return screen;}
static void ui_switch_screen(int next) {screen=next;switched++;}
static void notify(int kind,const char *text) {(void)kind;(void)text;notifications++;}
static void spi_bridge_set_alive(bool value) {alive=value;}
static void msgbox_open_info(void *p,const char *a,const char *b,int c) {(void)p;(void)a;(void)b;(void)c;dialogs++;}
static void msgbox_open(void *p,const char *a,const char *b,const char *c,void (*cb)(bool)) {(void)p;(void)a;(void)b;(void)c;(void)cb;dialogs++;}
static int c5_flasher_sync(void) {last_operation=ACT_SYNC;return ESP_OK;}
static int c5_flasher_reboot(void) {last_operation=ACT_REBOOT;return ESP_FAIL;}
static int c5_flasher_enter_download(void) {last_operation=ACT_DOWNLOAD;return ESP_OK;}
static void vTaskDelay(int ticks) {(void)ticks;}
static void vTaskDelete(void *p) {(void)p;}
static bool c5_reboot_overlay_show(void) {return overlay_ok;}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int stack,void *arg,int priority,void *handle,int core) {(void)fn;(void)name;(void)stack;(void)priority;(void)handle;(void)core;starts++;task_arg=arg;return task_ok;}
static void refresh_selection(void) {}
static void ui_feedback(int type) {(void)type;}
"""
for signature in ("static void c5_op_done(","static void c5_op_task(","static void c5_reboot_input(","static void on_op_confirm(","static esp_err_t start_operation(","esp_err_t ui_c5_status_run_maintenance(","static void completion_poll(","void ui_c5_status_close(","static void c5_status_input("):
    code+=function(signature)
code+=r"""
int main(void) {
 input_event_t ok={INPUT_BTN_OK,INPUT_ACTION_PRESS},back={INPUT_BTN_BACK,INPUT_ACTION_PRESS};
 start_operation(ACT_SYNC);assert(s_is_busy && starts==1 && (intptr_t)task_arg==ACT_SYNC);
 s_sel=ACT_DOWNLOAD;c5_status_input(&ok,NULL);assert(s_pending==ACT_SYNC && dialogs==0);
 c5_status_input(&back,NULL);assert(screen==SCREEN_SETTINGS);
 int before=switched;c5_op_task(task_arg);assert(last_operation==ACT_SYNC);completion_poll(&timer);
 assert(!s_is_busy && s_pending==-1 && switched==before && notifications==0);
 screen=SCREEN_C5_STATUS;start_operation(ACT_DOWNLOAD);screen=SCREEN_SETTINGS;
 c5_op_task(task_arg);completion_poll(&timer);assert(!alive && dialogs==0 && !s_is_busy);
 screen=SCREEN_C5_STATUS;start_operation(ACT_SYNC);c5_op_task(task_arg);completion_poll(&timer);
 assert(screen==SCREEN_C5_STATUS && notifications==1);
 s_pending=ACT_REBOOT;overlay_ok=false;before=starts;on_op_confirm(true);assert(starts==before && !s_is_busy);
 overlay_ok=true;task_ok=false;on_op_confirm(true);assert(!s_is_busy && screen==SCREEN_C5_STATUS);
 screen=SCREEN_SETTINGS;before=starts;on_op_confirm(true);assert(starts==before);
 screen=SCREEN_C5_STATUS;c5_reboot_input(&back,NULL);assert(screen==SCREEN_SETTINGS);
 task_ok=true;s_pending=-1;s_completion_timer=NULL;
 assert(start_operation(ACT_SYNC)==ESP_ERR_INVALID_STATE&&!s_is_busy);
 s_completion_timer=&timer;assert(start_operation(ACT_SYNC)==ESP_OK);
 ui_c5_status_close();ui_c5_status_close();assert(!s_completion_timer&&atomic_load(&s_cancel_worker));
 c5_op_task(task_arg);assert(atomic_load(&s_worker_done)&&!atomic_load(&s_worker_running));
 screen=SCREEN_SETTINGS;completion_poll(&timer);assert(!s_is_busy);
 puts("PASS: C5 immutable operation, busy input, BACK, background completion and creation failure");
}
"""
test=WORK/"test.c";test.write_text(source.split("#include",1)[0]+code)
subprocess.run(["cc","-std=c11","-g","-fsanitize=address,undefined",str(test),"-o",str(WORK/"test")],check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
