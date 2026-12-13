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


"""Fault-inject native update screen resource creation; no real LVGL or device."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Applications/ui/screens/settings/c5_update_ui.c').read_text()
def extract(signature):
    start=source.index(signature); opening=source.index('{',start); end=opening+1; depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]
production='\n'.join(extract(s) for s in ('void ui_c5_update_close(void) {','void ui_c5_update_open(void) {','static void return_after_failure(void *context) {','static void deleted(lv_event_t *event) {','static lv_obj_t *make_label(lv_obj_t *parent, lv_color_t color) {'))
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
typedef struct {bool live;void(*delete_cb)(void*);} lv_obj_t;
typedef struct {void *target;} lv_event_t;
typedef int lv_timer_t;
typedef int lv_color_t;
#define MARGIN 12
#define GAP 8
#define ACTION_HEIGHT 36
#define BAR_HEIGHT 12
#define PERCENT_MAX 100
#define POLL_MS 200
#define UI_CHROME_HEADER_H 36
#define UI_CHROME_FOOTER_H 28
#define LV_EVENT_DELETE 1
#define LV_EVENT_CLICKED 2
#define LV_FLEX_FLOW_COLUMN 0
#define LV_OBJ_FLAG_SCROLLABLE 0
#define LV_TEXT_ALIGN_CENTER 0
#define LV_LABEL_LONG_WRAP 0
#define NOTIFY_WARNING 0
#define SCREEN_C5_UPDATE 1
#define SCREEN_SETTINGS_DEV 2
#define ESP_LOGE(...) ((void)0)
static const int lv_font_montserrat_12=12;
static struct {int bg_secondary,border_accent,text_main,text_secondary;} current_theme={1,2,3,4};
static lv_obj_t pool[32];static int used,calls,fail_at,width=240,height=320,timers,loads,returns,notifications,errors,current;
static lv_timer_t timer;
static lv_obj_t *s_screen,*s_body,*s_title,*s_detail,*s_bar,*s_progress,*s_action,*s_action_text;
static lv_timer_t *s_timer;
static bool s_confirm;
static void(*queued)(void*);
static bool fail(void){return ++calls==fail_at;}
static lv_obj_t *create(lv_obj_t *parent){if(parent)assert(parent->live);if(fail())return NULL;assert(used<32);pool[used]=(lv_obj_t){.live=true};return &pool[used++];}
static void check(lv_obj_t *obj){assert(obj&&obj->live);}
static lv_obj_t *ui_chrome_screen_create(void){return create(NULL);}
static void *lv_obj_add_event_cb(lv_obj_t *obj,void(*cb)(lv_event_t*),int code,void *data){check(obj);assert(!data);if(fail())return NULL;if(code==LV_EVENT_DELETE)obj->delete_cb=(void(*)(void*))cb;return obj;}
static lv_obj_t *ui_chrome_header(lv_obj_t *obj,const char *title,const char *icon){(void)title;(void)icon;return create(obj);}
static lv_obj_t *ui_chrome_footer(lv_obj_t *obj,const char *text){(void)text;return create(obj);}
static lv_obj_t *control_skin_card_create(lv_obj_t *parent,int w,int h){assert(w>0&&w<=width&&h>0&&h<=height);return create(parent);}
static lv_obj_t *control_skin_progress_create(lv_obj_t *obj){return create(obj);}
static lv_obj_t *lv_label_create(lv_obj_t *obj){return create(obj);}
static void lv_obj_delete(lv_obj_t *obj){check(obj);if(obj->delete_cb){lv_event_t event={obj};obj->delete_cb(&event);}for(int i=0;i<used;i++)pool[i].live=false;}
static void *lv_event_get_target(lv_event_t *event){return event->target;}
static int ui_screen_w(void){return width;}
static int ui_screen_h(void){return height;}
static int lv_pct(int x){return x;}
#define lv_obj_set_pos(obj,...) check(obj)
#define ui_scroll_vertical(obj) check(obj)
#define lv_obj_set_style_bg_color(obj,...) check(obj)
#define lv_obj_set_style_border_color(obj,...) check(obj)
#define lv_obj_set_style_pad_all(obj,...) check(obj)
#define lv_obj_set_style_pad_row(obj,...) check(obj)
#define lv_obj_set_flex_flow(obj,...) check(obj)
#define lv_obj_set_size(obj,...) check(obj)
#define lv_bar_set_range(obj,...) check(obj)
#define lv_obj_remove_flag(obj,...) check(obj)
#define lv_obj_set_style_text_align(obj,...) check(obj)
#define lv_obj_center(obj) check(obj)
#define lv_obj_set_width(obj,...) check(obj)
#define lv_label_set_long_mode(obj,...) check(obj)
#define lv_obj_set_style_text_font(obj,...) check(obj)
#define lv_obj_set_style_text_color(obj,...) check(obj)
static void refresh(lv_timer_t *value){(void)value;assert(s_timer&&s_screen);}
static void input(void *event,void *context){(void)event;(void)context;}
static void clicked(lv_event_t *event){(void)event;}
static void deleted(lv_event_t *event);
static void return_after_failure(void *context);
static lv_obj_t *make_label(lv_obj_t *parent,lv_color_t color);
static lv_timer_t *lv_timer_create(void(*fn)(lv_timer_t*),int period,void *data){assert(fn==refresh&&period==200&&!data);if(fail())return NULL;timers++;return &timer;}
static void lv_timer_delete(lv_timer_t *value){assert(value==&timer&&timers==1);timers--;}
static void ui_input_set_screen_handler(void(*fn)(void*,void*),void *context){assert(fn==input&&!context);}
static void ui_screen_load(lv_obj_t *obj){check(obj);assert(s_timer);loads++;}
static void ui_async_call(void(*fn)(void*),void *context){assert(!context);queued=fn;}
static void led_signal_error(void){errors++;}
static void notify(int type,const char *text){(void)type;(void)text;notifications++;}
static int ui_current_screen(void){return current;}
static void ui_switch_screen(int id){assert(id==SCREEN_SETTINGS_DEV);current=id;returns++;}
"""
cases=r"""
static void reset(int failure){used=calls=timers=loads=returns=notifications=errors=0;fail_at=failure;s_screen=NULL;s_timer=NULL;queued=NULL;current=0;}
int main(void){
 for(int orientation=0;orientation<2;orientation++){
  width=orientation?320:240;height=orientation?240:320;
  reset(0);ui_c5_update_open();assert(loads==1&&timers==1&&!queued);int points=calls;assert(points>10);ui_c5_update_close();lv_obj_delete(s_screen);
  for(int failure=1;failure<=points;failure++){
   reset(failure);ui_c5_update_open();assert(!loads&&!timers&&!s_screen&&queued&&errors==1&&notifications==1);for(int i=0;i<used;i++)assert(!pool[i].live);
   current=SCREEN_C5_UPDATE;queued(NULL);assert(returns==1);current=SCREEN_SETTINGS_DEV;queued(NULL);assert(returns==1);
   fail_at=0;ui_c5_update_open();assert(loads==1&&timers==1);ui_c5_update_close();lv_obj_delete(s_screen);assert(!s_screen&&!timers);
  }
 }
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-c5-update-alloc-') as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include',1)[0]+fixture+production+cases)
    subprocess.run(['cc','-std=c11','-fsanitize=address,undefined','-g',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('C5 update screen creation failures, timer cleanup and retry passed at both logical sizes')
