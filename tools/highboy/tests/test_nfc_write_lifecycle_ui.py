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

"""NFC writer close must not block LVGL or release source data before worker completion."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'nfc-write-lifecycle'
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/'screens/nfc/nfc_write_ui.c').read_text()
def function(signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]+'\n'
code=source.split('#include',1)[0]+r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define ESP_OK 0
#define HB_NFC_ERR_INTERNAL 1
#define HIGHBOY_NFC_CONFIG_DEFAULT() 0
typedef int highboy_nfc_config_t;
typedef struct {int phase;} nfc_mfc_write_progress_t;
typedef struct {int err;} nfc_mfc_write_result_t;
static int s_mux;
static bool s_cancel,s_result_ready;
static atomic_bool s_is_worker_busy;
static nfc_mfc_write_progress_t s_write_progress;
static nfc_mfc_write_result_t s_write_result;
static lv_timer_t *s_timer;
static lv_obj_t *s_screen,*s_body,*s_card_panel,*s_status,*s_detail,*s_progress,*s_footer;
static char s_message[32]="retained text";
static struct {char path[32];} s_dumps[1]={ {.path="retained path"} };
static bool is_text=true;
static unsigned reads,keyboard_closes,msgbox_closes;
static bool selected_is_text(void) {return is_text;}
static int selected_dump_index(void) {return 0;}
static bool keyboard_is_open(void) {return true;}
static void keyboard_close(void) {++keyboard_closes;}
static bool msgbox_is_open(void) {return true;}
static void msgbox_close(void) {++msgbox_closes;}
static bool highboy_nfc_is_initialized(void) {return true;}
static int highboy_nfc_init(highboy_nfc_config_t *cfg) {(void)cfg;return ESP_OK;}
static void vTaskDelete(void *p) {(void)p;}
static int write_mock(const char *text,bool (*cancel)(void*),void (*progress)(const nfc_mfc_write_progress_t*,void*),void *ctx,nfc_mfc_write_result_t *result) {
 (void)result;assert(atomic_load(&s_is_worker_busy));assert(cancel(ctx));
 assert(strcmp(text,is_text?"retained text":"retained path")==0);++reads;
 nfc_mfc_write_progress_t update={.phase=7};progress(&update,ctx);return 1;
}
#define nfc_mfc_write_text_1k write_mock
#define nfc_mfc_write_data_1k write_mock
static void tick(lv_timer_t *t) {(void)t;}
"""
for signature in ('static bool cancel_cb(', 'static void progress_cb(', 'static void write_task(', 'void ui_nfc_write_stop(', 'static void screen_deleted('):code+=function(signature)
code+=r"""
int main(void) {
 lv_init();lv_display_create(240,320);
 for(int i=0;i<2;++i) {
  is_text=i==0;atomic_store(&s_is_worker_busy,true);s_cancel=false;s_result_ready=false;
  s_screen=lv_obj_create(NULL);s_body=lv_obj_create(s_screen);s_timer=lv_timer_create(tick,50,NULL);
  lv_obj_add_event_cb(s_screen,screen_deleted,LV_EVENT_DELETE,NULL);
  lv_obj_t *old=lv_obj_create(NULL);lv_obj_add_event_cb(old,screen_deleted,LV_EVENT_DELETE,NULL);lv_obj_delete(old);assert(!s_cancel&&s_timer);
  ui_nfc_write_stop();assert(s_cancel&&s_is_worker_busy&&!s_timer&&!s_body);ui_nfc_write_stop();
  lv_obj_delete(s_screen);assert(!s_screen&&s_is_worker_busy);
  write_task(NULL);assert(!s_is_worker_busy&&s_result_ready&&s_write_progress.phase==7);
 }
 assert(reads==2&&keyboard_closes==6&&msgbox_closes==6);
 puts("PASS: writer cancellation is nonblocking, UI timers removed, source survives until worker finishes, stale DELETE ignored");
}
"""
(WORK/'test.c').write_text(code)
cmd=['cc','-std=gnu11','-fsanitize=address,undefined','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(BASE),'-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(WORK/'test.c'),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(cmd,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
