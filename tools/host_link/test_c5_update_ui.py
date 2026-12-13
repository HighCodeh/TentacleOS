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


"""Test native C5 update admission and Back/close semantics with production handlers."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / 'firmware_p4/components/Applications/ui/screens/settings/c5_update_ui.c').read_text()
def extract(signature):
    start=source.index(signature); opening=source.index('{',start); end=opening+1; depth=1
    while depth:
        depth += (source[end]=='{')-(source[end]=='}'); end+=1
    return source[start:end]
production='\n'.join(extract(s) for s in (
    'void ui_c5_update_close(void) {', 'esp_err_t ui_c5_update_start_confirmed(void) {',
    'static void input(const input_event_t *event, void *context) {',
    'static void deleted(lv_event_t *event) {'))
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int lv_obj_t;
typedef int lv_timer_t;
typedef struct {void *target;} lv_event_t;
typedef struct {int action,button;} input_event_t;
typedef struct {bool is_active;} c5_update_snapshot_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 259
#define ESP_ERR_NO_MEM 257
#define SCROLL_STEP 40
#define LV_ANIM_OFF 0
#define NOTIFY_WARNING 1
enum {SCREEN_C5_UPDATE=1,SCREEN_SETTINGS_DEV,INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_BACK,INPUT_BTN_OK};
static lv_obj_t obj,body;
static lv_timer_t timer;
static lv_obj_t *s_screen,*s_body;
static lv_timer_t *s_timer;
static bool s_confirm,active;
static int current=SCREEN_C5_UPDATE,start_error,starts,refreshes,deleted_timers,notifications,switches;
static void refresh(lv_timer_t *unused){(void)unused;refreshes++;}
static int ui_current_screen(void){return current;}
static void lv_timer_delete(lv_timer_t *t){assert(t==&timer);deleted_timers++;}
static int c5_update_start(uint32_t *generation){starts++;assert(s_screen&&s_timer&&current==SCREEN_C5_UPDATE);if(active)return ESP_ERR_INVALID_STATE;if(!start_error){*generation=starts;active=true;}return start_error;}
static void c5_update_get(c5_update_snapshot_t *snapshot){snapshot->is_active=active;}
static void lv_obj_scroll_by(lv_obj_t *o,int x,int y,int animation){assert(o==&body&&!x&&(y==40||y==-40)&&!animation);}
static void notify(int type,const char *text){(void)text;assert(type==NOTIFY_WARNING);notifications++;}
void ui_c5_update_close(void);
static void ui_switch_screen(int screen){assert(screen==SCREEN_SETTINGS_DEV);ui_c5_update_close();current=screen;switches++;}
static void *lv_event_get_target(lv_event_t *event){return event->target;}
"""
cases=r"""
static void open_screen(void){s_screen=&obj;s_body=&body;s_timer=&timer;current=SCREEN_C5_UPDATE;}
int main(void){
 input_event_t failed_back={INPUT_ACTION_PRESS,INPUT_BTN_BACK};
 input(&failed_back,NULL);assert(switches==1);switches=0;
 assert(ui_c5_update_start_confirmed()==ESP_ERR_INVALID_STATE&&!starts);
 s_screen=&obj;assert(ui_c5_update_start_confirmed()==ESP_ERR_INVALID_STATE&&!starts);
 open_screen();current=SCREEN_SETTINGS_DEV;assert(ui_c5_update_start_confirmed()==ESP_ERR_INVALID_STATE&&!starts);
 open_screen();input_event_t ok={INPUT_ACTION_PRESS,INPUT_BTN_OK},back={INPUT_ACTION_PRESS,INPUT_BTN_BACK};
 input(&ok,NULL);assert(s_confirm&&!starts);input(&back,NULL);assert(!s_confirm&&!switches);
 input(&ok,NULL);input(&ok,NULL);assert(starts==1&&active&&!s_confirm);
 input(&ok,NULL);assert(starts==1);input(&back,NULL);assert(s_timer==NULL&&active&&switches==1);
 ui_c5_update_close();assert(deleted_timers==1&&active);
 open_screen();input(&ok,NULL);assert(starts==1&&active);
 lv_event_t old={&body};deleted(&old);assert(s_screen&&s_timer);
 lv_event_t own={&obj};deleted(&own);assert(!s_screen&&!s_timer&&active);
 open_screen();active=false;start_error=ESP_ERR_NO_MEM;
 input(&ok,NULL);input(&ok,NULL);assert(starts==2&&!active&&!s_confirm&&notifications==1);
 input(&back,NULL);assert(switches==2&&!s_timer);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-c5-update-ui-') as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include',1)[0]+fixture+production+cases)
    subprocess.run(['cc','-std=c11','-fsanitize=address,undefined','-g',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('C5 update confirmation, close/reentry, worker survival and startup failure passed')
