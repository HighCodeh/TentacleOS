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


"""Real global LoRa notification UI; fake RF/storage with native LVGL rendering."""
from pathlib import Path
import subprocess, sys
from PIL import Image
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'lora-notifications'
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/'components/notify/lora_notify_ui.c').read_text().split('#include',1)[0]
for name in ('dropdown_ui.h','keyboard_ui.h','lora_chat_ui.h','msgbox_ui.h','power_policy.h',
             'ui_chrome.h','ui_feedback.h','ui_manager.h','ui_metrics.h','ui_theme.h','nvs.h'):
    (WORK/name).write_text(NOTICE+'#pragma once\n')
(WORK/'esp_attr.h').write_text(NOTICE+'#define EXT_RAM_BSS_ATTR\n')
(WORK/'esp_err.h').write_text(NOTICE+"""#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NVS_NOT_FOUND 0x1102
""")
(WORK/'esp_log.h').write_text(NOTICE+"""#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
""")
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "lora_session.h"
#define UI_CHROME_HEADER_H 42
#define UI_FB_READ 1
#define NVS_READONLY 0
#define NVS_READWRITE 1
typedef int nvs_handle_t;
static int nvs_error,commit_error,cursor_error;
static uint8_t persisted,staged;
static unsigned commits,opens,closes,cues,refreshed;
static bool asleep,locked,keyboard,dialog,dropdown;
static lora_proto_t reading;
static lora_msg_t history[300];static unsigned total;
static struct {lv_color_t bg_primary,text_main,text_secondary,border_accent;} current_theme;
static int nvs_open(const char *space,int mode,nvs_handle_t *handle) {
 assert(strcmp(space,"lora_ui")==0);(void)mode;if(nvs_error)return nvs_error;*handle=1;++opens;return 0;
}
static int nvs_get_u8(nvs_handle_t handle,const char *key,uint8_t *out) {
 assert(handle==1 && strcmp(key,"msg_alerts")==0);*out=persisted;return 0;
}
static int nvs_set_u8(nvs_handle_t handle,const char *key,uint8_t value) {
 assert(handle==1 && strcmp(key,"msg_alerts")==0 && value<=1);staged=value;return 0;
}
static int nvs_commit(nvs_handle_t handle) {
 assert(handle==1);++commits;if(commit_error)return commit_error;persisted=staged;return 0;
}
static void nvs_close(nvs_handle_t handle) {assert(handle==1);++closes;}
esp_err_t lora_session_msg_cursor(uint32_t *out) {if(cursor_error)return cursor_error;*out=total;return 0;}
uint16_t lora_session_msg_since(uint32_t *seq,lora_msg_t *out,uint16_t maximum) {
 uint16_t n=0;while(*seq<total && n<maximum)out[n++]=history[(*seq)++];return n;
}
static lora_proto_t ui_lora_chat_reading_protocol(void) {return reading;}
static void ui_lora_chat_refresh_unread(void) {++refreshed;}
static bool ui_input_is_locked(void){return locked;}
static bool keyboard_is_open(void){return keyboard;}
static bool msgbox_is_open(void){return dialog;}
static bool dropdown_ui_is_open(void){return dropdown;}
static bool power_policy_is_asleep(void){return asleep;}
static void ui_feedback(int type){assert(type==UI_FB_READ);++cues;}
static int32_t ui_screen_w(void){return lv_display_get_horizontal_resolution(NULL);}
'''
code+='\n#include "'+str(UI/'components/notify/lora_notify_ui.c')+'"\n'
code+=r'''
static void add(lora_proto_t proto,bool outgoing,bool rf,const char *text){
 assert(total<300);history[total++]=(lora_msg_t){.proto=proto,.outgoing=outgoing,.has_rf=rf};
 snprintf(history[total-1].who,sizeof(history[total-1].who),"Anssi - laboratory node");
 snprintf(history[total-1].text,sizeof(history[total-1].text),"%s",text);
}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b){(void)a;(void)b;lv_display_flush_ready(d);}
static void bounds(void){
 lv_obj_update_layout(lv_layer_top());lv_area_t card;lv_obj_get_coords(s_card,&card);
 assert(card.x1>=0 && card.x2<ui_screen_w());assert(card.y1>=UI_CHROME_HEADER_H);
 assert(card.y2<lv_display_get_vertical_resolution(NULL)-32);
 lv_obj_t *labels[]={s_title,s_who,s_preview,s_hint};
 for(unsigned i=0;i<4;++i){lv_area_t a;lv_obj_get_coords(labels[i],&a);
  assert(a.x1>=card.x1 && a.x2<=card.x2 && a.y1>=card.y1 && a.y2<=card.y2);
  assert(!lv_obj_has_flag(labels[i],LV_OBJ_FLAG_CLICKABLE));
  if(i<3){lv_area_t next;lv_obj_get_coords(labels[i+1],&next);assert(a.y2<next.y1);}
 }
 assert(!lv_obj_has_flag(s_card,LV_OBJ_FLAG_CLICKABLE));
}
static void shot(unsigned wide,unsigned light){
 bounds();lv_refr_now(NULL);lv_draw_buf_t *image=lv_snapshot_take(lv_layer_top(),LV_COLOR_FORMAT_RGB888);assert(image);
 char path[64];snprintf(path,sizeof(path),"banner-%u-%u.ppm",wide,light);FILE *f=fopen(path,"wb");assert(f);
 fprintf(f,"P6\n%u %u\n255\n",image->header.w,image->header.h);
 for(unsigned y=0;y<image->header.h;++y)for(unsigned x=0;x<image->header.w;++x){
  uint8_t *p=image->data+y*image->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};fwrite(rgb,1,3,f);
 }fclose(f);lv_draw_buf_destroy(image);
}
int main(void){
 lv_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
 lv_obj_t *screen=lv_obj_create(NULL);lv_screen_load(screen);
 nvs_error=7;assert(lora_notify_ui_init()==7 && s_poll==NULL);nvs_error=0;
 add(LORA_PROTO_MESHCORE,false,true,"Old message");assert(lora_notify_ui_init()==0);
 assert(!lora_notify_ui_enabled());poll_cb(NULL);assert(s_card==NULL);
 add(LORA_PROTO_MESHCORE,false,true,"Disabled backlog");assert(lora_notify_ui_set_enabled(true)==0);
 assert(persisted==1);poll_cb(NULL);assert(s_card==NULL && cues==0);
 add(LORA_PROTO_MESHCORE,true,true,"Outgoing");add(LORA_PROTO_MESHCORE,false,false,"MQTT");
 add(LORA_PROTO_NONE,false,true,"No session");poll_cb(NULL);assert(cues==0 && s_card==NULL);
 add(LORA_PROTO_MESHCORE,false,true,"Hello Vini! The next radio test is ready. Meet us at the laboratory.");
 poll_cb(NULL);assert(s_card && cues==1 && lora_notify_ui_unread(LORA_PROTO_MESHCORE)==1);
 assert(lv_screen_active()==screen);lv_obj_t *next=lv_obj_create(NULL);lv_screen_load(next);lv_obj_delete(screen);
 poll_cb(NULL);assert(s_card && lv_screen_active()==next);
 for(unsigned wide=0;wide<2;++wide)for(unsigned light=0;light<2;++light){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.bg_primary=lv_color_hex(light?0xf5eeff:0x160a25);
  current_theme.text_main=lv_color_hex(light?0x180d2b:0xffffff);
  current_theme.text_secondary=lv_color_hex(light?0x55416b:0xc4b2d8);
  current_theme.border_accent=lv_color_hex(light?0x702eba:0xb98aff);
  lv_obj_set_style_bg_opa(lv_layer_top(),LV_OPA_COVER,0);
  lv_obj_set_style_bg_color(lv_layer_top(),lv_color_hex(light?0xffffff:0),0);
  poll_cb(NULL);shot(wide,light);
 }
 add(LORA_PROTO_MESHCORE,false,true,"Second\nmessage");poll_cb(NULL);
 assert(cues==1 && lora_notify_ui_unread(LORA_PROTO_MESHCORE)==2);
 assert(strchr(lv_label_get_text(s_preview),'\n')==NULL);
 lv_tick_inc(BANNER_MS);poll_cb(NULL);assert(s_card==NULL);
 add(LORA_PROTO_MESHTASTIC,false,true,"Meshtastic message");poll_cb(NULL);
 assert(cues==2 && lora_notify_ui_unread(LORA_PROTO_MESHTASTIC)==1);
 reading=LORA_PROTO_MESHTASTIC;poll_cb(NULL);assert(!s_card && lora_notify_ui_unread(reading)==0);
 add(reading,false,true,"Already reading");poll_cb(NULL);assert(!s_card && cues==2);
 reading=LORA_PROTO_NONE;asleep=true;
 lv_tick_inc(BANNER_MS);add(LORA_PROTO_MESHCORE,false,true,"Screen asleep");poll_cb(NULL);
 assert(s_card==NULL && cues==3 && s_has_pending);
 asleep=false;poll_cb(NULL);assert(s_card && !s_has_pending);
 keyboard=true;poll_cb(NULL);assert(!s_card && s_has_pending);keyboard=false;poll_cb(NULL);assert(s_card);
 locked=true;poll_cb(NULL);assert(!s_card);locked=false;poll_cb(NULL);assert(s_card);
 dropdown=true;poll_cb(NULL);assert(!s_card);dropdown=false;poll_cb(NULL);assert(s_card);
 dialog=true;poll_cb(NULL);assert(!s_card);dialog=false;poll_cb(NULL);assert(s_card);
 commit_error=9;assert(lora_notify_ui_set_enabled(false)==9 && lora_notify_ui_enabled() && s_card);
 commit_error=0;cursor_error=8;assert(lora_notify_ui_set_enabled(false)==8 && lora_notify_ui_enabled());cursor_error=0;
 assert(lora_notify_ui_set_enabled(false)==0 && !s_card && !lora_notify_ui_unread(LORA_PROTO_MESHCORE));
 assert(!persisted);add(LORA_PROTO_MESHCORE,false,true,"Off again");poll_cb(NULL);assert(!s_card);
 assert(lora_notify_ui_set_enabled(true)==0);add(LORA_PROTO_MESHCORE,false,true,"New after enable");poll_cb(NULL);assert(s_card);
 lv_obj_delete(s_card);assert(s_card==NULL);
 clear_unread();lv_timer_delete(s_poll);s_poll=NULL;s_is_enabled=false;
 assert(lora_notify_ui_init()==0 && lora_notify_ui_enabled());poll_cb(NULL);assert(!s_card);
 for(unsigned i=0;i<120;++i)add(LORA_PROTO_MESHCORE,false,true,"Burst");
 for(unsigned i=0;i<5;++i)poll_cb(NULL);assert(lora_notify_ui_unread(LORA_PROTO_MESHCORE)==99);
 lv_obj_update_layout(lv_layer_top()); assert(strstr(lv_label_get_text(s_title),"99+ new"));assert(opens==closes);
 assert(lora_notify_ui_unread(LORA_PROTO_NONE)==0);assert(lora_notify_ui_unread(99)==0);
 puts("PASS global LoRa alerts: opt-in/persistence/failure, RF-only, no replay, unread, batching, screen lifecycle, idle/modal deferral, no input capture, both orientations/themes");
}
'''
source=WORK/'test.c';source.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',
 '-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(WORK),'-I'+str(BASE),
 '-I'+str(UI/'components/notify/include'),
 '-I'+str(ROOT/'firmware_p4/components/Applications/LoRa/session/include'),
 '-I'+str(ROOT/'firmware_p4/components/Drivers/sx1262/include'),
 '-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(source),
 str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],cwd=WORK,check=True,timeout=30)
for ppm in WORK.glob('*.ppm'):
    Image.open(ppm).save(ppm.with_suffix('.png'))
    ppm.with_suffix('.ppm.license').write_text(NOTICE)
    ppm.with_suffix('.png.license').write_text(NOTICE)
