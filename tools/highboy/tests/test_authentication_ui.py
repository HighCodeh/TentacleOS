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

"""Render and exercise the production Authentication screen with real LVGL."""
from pathlib import Path
import json
import os
import subprocess
import sys
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "authentication"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/hid/authentication_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)


for name in ("st7789.h", "assets_manager.h", "led_control.h", "ui_manager.h", "header_ui.h",
             "lv_port_indev.h", "tos_config.h", "haptic.h", "ui_feedback.h", "notify_ui.h", "input_manager.h", "buttons_gpio.h"):
    write(name, "")
write("esp_err.h", """typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
""")
write("esp_attr.h", "#define EXT_RAM_BSS_ATTR\n")
write("esp_log.h", """#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
""")
write("esp_heap_caps.h", """#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void *heap_caps_calloc(size_t n,size_t size,int caps){assert(caps==3);return calloc(n,size);}
static void heap_caps_free(void *p){free(p);}
""")
write("esp_timer.h", "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
write("psa/crypto.h", "#include <stdint.h>\ntypedef uint32_t psa_algorithm_t;\n")
write("keyboard_ui.h", """#include <stdbool.h>
enum {KEYBOARD_TEXT,KEYBOARD_PASSWORD};
typedef struct {const char *title;unsigned max_chars,min_chars;int mode;} keyboard_config_t;
static bool keyboard_is_open(void);
static void keyboard_close(void);
static void keyboard_open_config(const keyboard_config_t *,void (*)(const char *,void *),void *);
""")
manager = (UI / "include/ui_manager.h").read_text()
a = manager.index("typedef enum {")
b = manager.index("} screen_id_t;", a) + len("} screen_id_t;")
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "auth_service.h"
#include "keyboard_ui.h"
#include "sys_time.h"
ui_theme_t current_theme;
""" + manager[a:b] + r"""
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE};
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT};
typedef struct {int action,button;} input_event_t;
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
#define NOTIFY_WARNING 1
static void (*handler)(const input_event_t *,void *);
static screen_id_t current_screen,last_screen;
static unsigned errors,transitions,opens,submits,closes,confirmations;
static bool fail_open,keyboard_visible;
static sys_time_state_t clock_state=SYS_TIME_STATE_SYNCED;
static uint32_t physical_press;
static uint32_t active_ticket,last_id;
static screen_id_t return_screen;
static auth_service_snapshot_t device_state;
static auth_service_op_t last_operation;
static bool decision;
static void (*keyboard_callback)(const char *,void *);
static void *keyboard_context;
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx){assert(!ctx);handler=cb;}
static screen_id_t ui_current_screen(void){return current_screen;}
static void ui_switch_screen(screen_id_t screen){last_screen=current_screen=screen;transitions++;}
static void led_signal_error(void){errors++;}
static void led_signal_warning(void){}
static void ui_feedback(int value){assert(value==UI_FB_NAV||value==UI_FB_SELECT);}
static void clear_slot(lv_event_t *event){lv_obj_t **slot=lv_event_get_user_data(event);if(*slot==lv_event_get_target(event))*slot=NULL;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root){*slot=root;lv_obj_add_event_cb(root,clear_slot,LV_EVENT_DELETE,slot);lv_screen_load(root);}
static void header_ui_create(lv_obj_t *parent){(void)parent;}
static void header_ui_create_snapshot(lv_obj_t *parent){(void)parent;}
static lv_group_t *main_group;
static lv_image_dsc_t *assets_get(const char *path){(void)path;return NULL;}
static void notify(int type,const char *message){assert(type==NOTIFY_WARNING&&message);}
static const char *esp_err_to_name(esp_err_t error){(void)error;return "fixture";}
int64_t esp_timer_get_time(void){return (int64_t)lv_tick_get()*1000;}
static uint32_t input_physical_press_generation(int button){assert(button==INPUT_BTN_OK);return physical_press;}
static bool keyboard_is_open(void){return keyboard_visible;}
static void keyboard_close(void){keyboard_visible=false;}
static void keyboard_open_config(const keyboard_config_t *cfg,void (*cb)(const char *,void *),void *ctx){assert(cfg->max_chars);keyboard_visible=true;keyboard_callback=cb;keyboard_context=ctx;}
void auth_crypto_wipe(void *data,size_t size){memset(data,0,size);}
uint32_t auth_service_ticket(void){return active_ticket;}
esp_err_t auth_service_open(auth_service_owner_t owner,const char *password,bool create,uint32_t *ticket){
 assert(owner==AUTH_SERVICE_NATIVE&&password);(void)create;opens++;if(fail_open)return ESP_ERR_NO_MEM;
 *ticket=active_ticket=11;device_state=(auth_service_snapshot_t){.ticket=11,.owner=owner,.phase=AUTH_SERVICE_OPENING,.is_busy=true};return ESP_OK;
}
esp_err_t auth_service_snapshot(uint32_t ticket,auth_service_snapshot_t *out){if(ticket!=device_state.ticket)return ESP_ERR_INVALID_STATE;*out=device_state;return ESP_OK;}
esp_err_t auth_service_peek(uint32_t ticket,auth_service_snapshot_t *out){return auth_service_snapshot(ticket,out);}
esp_err_t auth_service_submit(uint32_t ticket,auth_service_op_t operation,uint32_t id,const char *text){
 assert(ticket==active_ticket);assert(!device_state.is_busy);last_id=id;(void)text;++submits;last_operation=operation;device_state.operation=operation;device_state.is_busy=true;return ESP_OK;
}
esp_err_t auth_service_close(uint32_t ticket){assert(ticket==device_state.ticket);closes++;device_state.phase=AUTH_SERVICE_CLOSING;device_state.is_busy=true;return ESP_OK;}
esp_err_t auth_service_confirm(uint32_t ticket,uint32_t presence,bool allow){
 assert(ticket==active_ticket&&presence==device_state.presence_ticket);confirmations++;decision=allow;device_state.is_presence=false;return ESP_OK;
}
void ui_time_set_return(screen_id_t screen){return_screen=screen;}
sys_time_state_t sys_time_state(void){return clock_state;}
"""
for name in ("components/button/control_glyphs.c", "components/button/control_skin_ui.c",
             "components/scroll/ui_scroll.c", "components/file_icon/file_icon_ui.c",
             "components/list/ui_list.c", "components/toggle/toggle_ui.c",
             "components/intensity_bar/intensity_bar_ui.c", "components/chrome/ui_chrome.c",
             "components/menu_component/menu_component_ui.c"):
    path = UI / name
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code += r"""
static bool fail_timer;
static lv_timer_t *make_timer(lv_timer_cb_t cb,uint32_t period,void *data){return fail_timer?NULL:lv_timer_create(cb,period,data);}
#define lv_timer_create make_timer
"""
code += f'#include "{UI / "screens/hid/authentication_ui.c"}"\n#undef lv_timer_create\n'
code += r"""
static bool left_button_is_down(void){return false;}
static bool right_button_is_down(void){return false;}
static bool ok_button_is_down(void){return false;}
static bool back_button_is_down(void){return false;}
static void ui_input_consume_gesture(void){}
static void ui_input_lock(uint32_t duration){(void)duration;}
static unsigned modal_allocations,modal_fail_at;
static lv_obj_t *modal_object(lv_obj_t *p){return ++modal_allocations==modal_fail_at?NULL:lv_obj_create(p);}
static lv_obj_t *modal_label(lv_obj_t *p){return ++modal_allocations==modal_fail_at?NULL:lv_label_create(p);}
#define lv_obj_create modal_object
#define lv_label_create modal_label
#define lv_timer_create make_timer
#define TAG fixture_msgbox_tag
"""
code += f'#include "{UI / "components/message_box/msgbox_ui.c"}"\n#undef TAG\n'
code += r"""
#undef lv_obj_create
#undef lv_label_create
#undef lv_timer_create
#define TAG fixture_presence_tag
#define s_ticket presence_ticket
#define s_physical presence_physical
#define s_presence presence_sequence
"""
code += f'#include "{UI / "screens/hid/authentication_presence_ui.c"}"\n'
code += "#undef TAG\n#undef s_ticket\n#undef s_physical\n#undef s_presence\n"
code += r"""
static void settle(void){for(unsigned i=0;i<20;i++){lv_tick_inc(20);lv_timer_handler();}}
static void key(int button){input_event_t event={INPUT_ACTION_PRESS,button};handler(&event,NULL);settle();}
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *data){(void)area;(void)data;lv_display_flush_ready(display);}
static void snapshot(const char *name,unsigned wide,unsigned palette){
 lv_obj_update_layout(s_screen);lv_draw_buf_t *shot=lv_snapshot_take(s_screen,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[90];snprintf(path,sizeof(path),"%s-%u-%u.ppm",name,wide,palette);FILE *file=fopen(path,"wb");assert(file);
 fprintf(file,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;y++)for(unsigned x=0;x<shot->header.w;x++){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,file)==3);
 }
 assert(!fclose(file));lv_draw_buf_destroy(shot);
}
static void inside(lv_obj_t *child,lv_obj_t *parent){
 lv_area_t a,b;lv_obj_get_coords(child,&a);lv_obj_get_coords(parent,&b);
 if(!(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2)) fprintf(stderr,"bounds page=%d child=[%d,%d,%d,%d] parent=[%d,%d,%d,%d]\n",s_page,a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
 assert(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2);
}
static void choose(int index){while(s_menu.selected!=index)key(INPUT_BTN_DOWN);key(INPUT_BTN_OK);}
static void ready(void){device_state.phase=AUTH_SERVICE_READY;device_state.is_busy=false;device_state.error=ESP_OK;device_state.revision++;}
static void text(const char *value){assert(keyboard_visible);keyboard_visible=false;keyboard_callback(value,keyboard_context);settle();}
int main(void){
 lv_init();lv_display_t *display=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
"""
palettes = list(json.loads((ROOT / "firmware_p4/assets/config/screen/screen_themes.conf").read_text()).values())
code += "ui_theme_t palettes[]={" + ",".join("{" + ",".join(f".{key}=lv_color_hex({value})" for key,value in theme.items() if key!="icon_coverflow") + ",.text_secondary=lv_color_hex(0x999999)}" for theme in palettes[:2]) + "};\n"
code += r"""
 for(unsigned wide=0;wide<2;wide++)for(unsigned palette=0;palette<3;palette++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);current_theme=palettes[palette%2];current_theme.screen_base=lv_color_black();current_theme.bg_primary=lv_color_black();
  if(palette==2){current_theme.screen_base=lv_color_hex(0xf4f6fa);current_theme.bg_primary=lv_color_hex(0xffffff);
   current_theme.bg_secondary=lv_color_hex(0xe5eafa);current_theme.bg_item_top=lv_color_hex(0xffffff);current_theme.bg_item_bot=lv_color_hex(0xe5eafa);
   current_theme.text_main=lv_color_hex(0x101828);current_theme.text_secondary=lv_color_hex(0x344054);current_theme.border_accent=lv_color_hex(0x344caa);current_theme.border_selected=lv_color_hex(0x007c45);}

  active_ticket=0;device_state=(auth_service_snapshot_t){0};current_screen=SCREEN_AUTHENTICATION;authentication_ui_open();
  assert(s_is_ready&&s_page==PAGE_LOCKED);snapshot("locked",wide,palette);inside(s_menu.footer,s_screen);
  choose(1);assert(s_page==PAGE_CREATE);key(INPUT_BTN_BACK);assert(s_page==PAGE_LOCKED);
  choose(0);assert(keyboard_visible);text("password1");assert(s_page==PAGE_WAIT);ready();refresh(s_timer);assert(s_page==PAGE_MAIN);
  choose(4);assert(s_page==PAGE_VAULT);snapshot("vault-management",wide,palette);
  unsigned maintenance_requests=submits;
  choose(0);text("new password");assert(s_edit==EDIT_PASSWORD_CONFIRM);text("mismatched password");assert(submits==maintenance_requests&&s_password[0]==0);
  choose(0);text("new password");text(NULL);assert(s_password[0]==0&&submits==maintenance_requests);
  choose(0);text("new password");text("new password");assert(last_operation==AUTH_SERVICE_PASSWORD&&s_password[0]==0);
  refresh(s_timer);snapshot("vault-password-pending",wide,palette);key(INPUT_BTN_OK);assert(submits==maintenance_requests+1);
  ready();refresh(s_timer);assert(!strcmp(lv_label_get_text(s_value),"Completed"));snapshot("vault-password-saved",wide,palette);
  choose(1);text("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");assert(last_operation==AUTH_SERVICE_BACKUP);ready();refresh(s_timer);
  snapshot("vault-backup",wide,palette);assert(strstr(lv_label_get_text(s_detail),"authentication.backups/"));inside(s_detail,lv_obj_get_parent(s_detail));
  choose(2);assert(s_page==PAGE_ERASE);snapshot("vault-delete",wide,palette);key(INPUT_BTN_BACK);assert(s_page==PAGE_VAULT);
  choose(2);choose(1);assert(last_operation==AUTH_SERVICE_ERASE);ready();device_state.error=ESP_FAIL;refresh(s_timer);snapshot("vault-failed",wide,palette);assert(!strcmp(lv_label_get_text(s_value),"Not confirmed"));
  ready();refresh(s_timer);choose(2);choose(1);assert(last_operation==AUTH_SERVICE_ERASE);
  device_state.phase=AUTH_SERVICE_LOCKED;device_state.is_busy=false;device_state.error=ESP_OK;active_ticket=0;refresh(s_timer);assert(s_page==PAGE_LOCKED&&strstr(lv_label_get_text(s_detail),"Vault deleted"));snapshot("vault-deleted",wide,palette);
  choose(0);text("password1");ready();refresh(s_timer);assert(s_page==PAGE_MAIN);device_state.operation=0;

  choose(1);assert(keyboard_visible);text("otpauth://totp/batman%3Auser?secret=FEIJAO&issuer=batman&algorithm=SHA1&digits=6&period=30");
  assert(s_page==PAGE_ACCOUNTS&&last_operation==AUTH_SERVICE_ADD);
  ready();device_state.error=ESP_ERR_INVALID_ARG;refresh(s_timer);snapshot("invalid-uri",wide,palette);
  assert(!strcmp(lv_label_get_text(s_title),"Account import"));
  assert(!strcmp(lv_label_get_text(s_value),"Invalid URI"));assert(strstr(lv_label_get_text(s_detail),"Base32"));
  inside(s_detail,lv_obj_get_parent(s_detail));unsigned invalid_requests=submits;lv_tick_inc(2000);refresh(s_timer);assert(submits==invalid_requests);
  key(INPUT_BTN_BACK);assert(s_page==PAGE_MAIN);
  choose(0);assert(s_page==PAGE_ACCOUNTS&&last_operation==AUTH_SERVICE_NEXT);
  ready();device_state.entry=(auth_accounts_entry_t){.id=4,.type=AUTH_OTP_TOTP,.digits=6,.period=30};strcpy(device_state.entry.label,"Mail / Alice");strcpy(device_state.entry.issuer,"Example account");strcpy(device_state.code,"123456");device_state.remaining_seconds=21;
  refresh(s_timer);snapshot("totp",wide,palette);assert(!strcmp(lv_label_get_text(s_value),"123456"));inside(s_value,lv_obj_get_parent(s_value));
  ready();strcpy(device_state.code,"654321");device_state.remaining_seconds=20;refresh(s_timer);assert(!strcmp(lv_label_get_text(s_value),"654321"));
  ready();clock_state=SYS_TIME_STATE_ESTIMATED;unsigned prior_requests=submits;lv_tick_inc(2000);refresh(s_timer);assert(submits==prior_requests);
  clock_state=SYS_TIME_STATE_SYNCED;refresh(s_timer);assert(submits==prior_requests+1&&last_operation==AUTH_SERVICE_CODE);
  unsigned navigation_before=submits;
  key(INPUT_BTN_RIGHT);key(INPUT_BTN_LEFT);assert(submits==navigation_before&&s_pending_navigation==AUTH_SERVICE_PREVIOUS);
  ready();refresh(s_timer);assert(submits==navigation_before+1&&last_operation==AUTH_SERVICE_PREVIOUS&&last_id==4);
  ready();device_state.error=ESP_ERR_NOT_FOUND;device_state.entry.id=0;refresh(s_timer);
  assert(last_operation==AUTH_SERVICE_PREVIOUS&&last_id==0&&submits==navigation_before+2);
  ready();device_state.entry.id=96;device_state.entry.type=AUTH_OTP_HOTP;strcpy(device_state.entry.label,"Last account");refresh(s_timer);
  assert(s_selected_id==96&&s_menu.item_count==3);snapshot("previous",wide,palette);
  inside(s_previous_account,lv_obj_get_parent(s_previous_account));inside(s_next_account,lv_obj_get_parent(s_next_account));
  key(INPUT_BTN_RIGHT);assert(last_operation==AUTH_SERVICE_NEXT&&last_id==96);
  ready();device_state.error=ESP_ERR_NOT_FOUND;device_state.entry.id=0;refresh(s_timer);assert(last_id==0&&last_operation==AUTH_SERVICE_NEXT);
  ready();device_state.entry.id=4;refresh(s_timer);
  lv_obj_send_event(s_previous_account,LV_EVENT_SHORT_CLICKED,NULL);assert(last_operation==AUTH_SERVICE_PREVIOUS&&last_id==4);
  ready();device_state.entry.id=2;refresh(s_timer);
  lv_obj_send_event(s_next_account,LV_EVENT_SHORT_CLICKED,NULL);assert(last_operation==AUTH_SERVICE_NEXT&&last_id==2);
  ready();device_state.entry.id=4;refresh(s_timer);
  input_event_t repeat={INPUT_ACTION_REPEAT,INPUT_BTN_RIGHT};navigation_before=submits;handler(&repeat,NULL);assert(submits==navigation_before);
  ready();device_state.entry.id=0;device_state.error=ESP_ERR_NOT_FOUND;s_after_id=0;refresh(s_timer);snapshot("empty",wide,palette);
  assert(submits==navigation_before&&s_selected_id==0);
  ready();device_state.entry.id=4;device_state.entry.type=AUTH_OTP_HOTP;refresh(s_timer);choose(0);assert(last_operation==AUTH_SERVICE_HOTP);
  ready();refresh(s_timer);choose(1);assert(s_page==PAGE_DELETE);key(INPUT_BTN_BACK);assert(s_page==PAGE_ACCOUNTS);
  device_state.is_busy=true;key(INPUT_BTN_LEFT);assert(s_pending_navigation==AUTH_SERVICE_PREVIOUS);navigation_before=submits;
  key(INPUT_BTN_BACK);assert(s_page==PAGE_MAIN&&!s_pending_navigation);ready();refresh(s_timer);assert(submits==navigation_before);choose(2);assert(s_page==PAGE_PASSKEYS&&s_menu.item_count==0);snapshot("usb-stopped",wide,palette);
  assert(lv_color_eq(lv_obj_get_style_text_color(s_value,0),ui_semantic_on_surface(UI_COL_DANGER,current_theme.bg_item_top)));
  inside(lv_obj_get_parent(s_title),s_menu.items_cont);inside(s_value,lv_obj_get_parent(s_value));inside(s_detail,lv_obj_get_parent(s_detail));
  key(INPUT_BTN_OK);assert(last_operation==AUTH_SERVICE_PASSKEY_START);unsigned usb_requests=submits;key(INPUT_BTN_OK);assert(submits==usb_requests);
  key(INPUT_BTN_BACK);assert(s_page==PAGE_PASSKEYS&&s_usb_stop_requested);
  ready();device_state.is_passkey=true;refresh(s_timer);assert(last_operation==AUTH_SERVICE_PASSKEY_STOP&&submits==usb_requests+1);
  ready();device_state.is_passkey=false;refresh(s_timer);assert(!strcmp(lv_label_get_text(s_value),"Stopped"));
  lv_obj_send_event(s_usb_toggle,LV_EVENT_SHORT_CLICKED,NULL);assert(last_operation==AUTH_SERVICE_PASSKEY_START);
  ready();device_state.is_passkey=true;refresh(s_timer);snapshot("usb-waiting",wide,palette);
  assert(!strcmp(lv_label_get_text(s_usb_connection),"Waiting for USB"));
  assert(lv_color_eq(lv_obj_get_style_text_color(s_value,0),ui_semantic_on_surface(UI_COL_SUCCESS,current_theme.bg_item_top)));
  device_state.is_connected=true;refresh(s_timer);snapshot("usb-connected",wide,palette);
  assert(!strcmp(lv_label_get_text(s_usb_connection),"USB connected"));
  if(palette==2)assert(lv_color_luminance(lv_obj_get_style_text_color(s_value,0))<128);
  else assert(lv_color_eq(lv_obj_get_style_text_color(s_value,0),lv_color_hex(UI_COL_SUCCESS)));
  lv_obj_send_event(s_usb_toggle,LV_EVENT_SHORT_CLICKED,NULL);assert(last_operation==AUTH_SERVICE_PASSKEY_STOP);
  ready();device_state.error=ESP_FAIL;refresh(s_timer);assert(!lv_obj_has_state(s_usb_toggle,LV_STATE_DISABLED));assert(!strcmp(lv_label_get_text(s_value),"USB error"));snapshot("usb-error",wide,palette);
  key(INPUT_BTN_OK);assert(last_operation==AUTH_SERVICE_PASSKEY_STOP);
  ready();device_state.is_passkey=false;device_state.is_connected=false;refresh(s_timer);
  key(INPUT_BTN_OK);assert(last_operation==AUTH_SERVICE_PASSKEY_START);
  ready();device_state.is_passkey=true;device_state.is_presence=true;device_state.presence_ticket=3;strcpy(device_state.relying_party,"accounts.example.test");refresh(s_timer);assert(s_page==PAGE_PRESENCE);
  snapshot("presence",wide,palette);unsigned before=confirmations;lv_tick_inc(500);menu_component_select(&s_menu,1);lv_obj_send_event(s_menu.items[1],LV_EVENT_SHORT_CLICKED,NULL);assert(confirmations==before);
  ++physical_press;key(INPUT_BTN_OK);assert(confirmations==before+1&&decision);refresh(s_timer);assert(s_page==PAGE_PASSKEYS);
  device_state.is_passkey=false;ready();refresh(s_timer);key(INPUT_BTN_BACK);assert(s_page==PAGE_MAIN);choose(3);assert(s_page==PAGE_WAIT&&s_is_leaving);
  device_state.phase=AUTH_SERVICE_LOCKED;device_state.is_busy=false;refresh(s_timer);assert(last_screen==SCREEN_TIME&&return_screen==SCREEN_AUTHENTICATION);
  authentication_ui_close();lv_obj_delete(s_screen);assert(!s_timer&&!s_screen);
 }
 active_ticket=0;device_state=(auth_service_snapshot_t){0};current_screen=SCREEN_AUTHENTICATION;authentication_ui_open();choose(1);choose(1);text("password1");assert(s_edit==EDIT_CONFIRM&&keyboard_visible);keyboard_close();refresh(s_timer);assert(s_edit==EDIT_NONE&&s_password[0]==0);authentication_ui_close();lv_obj_delete(s_screen);
 fail_timer=true;current_screen=SCREEN_AUTHENTICATION;unsigned before=errors;authentication_ui_open();assert(!s_is_ready&&errors==before+1);key(INPUT_BTN_BACK);assert(last_screen==SCREEN_HID_MENU);lv_obj_delete(s_screen);fail_timer=false;
 for(unsigned i=0;i<20;i++){current_screen=SCREEN_AUTHENTICATION;authentication_ui_open();authentication_ui_close();lv_obj_delete(s_screen);assert(!s_screen&&!s_timer);}

 current_screen=SCREEN_HID_MENU;active_ticket=23;device_state=(auth_service_snapshot_t){.ticket=23,.phase=AUTH_SERVICE_READY,.owner=AUTH_SERVICE_COMPANION,.is_passkey=true,.is_presence=true,.presence_ticket=1};
 lv_obj_t *origin=lv_obj_create(NULL);lv_screen_load(origin);s_screen=origin;
 authentication_presence_ui_poll();assert(msgbox_is_owned(decide));settle();snapshot("remote-presence",1,2);
 lv_obj_update_layout(origin);inside(panel,origin);inside(btn_objs[0],panel);inside(btn_objs[1],panel);
 before=confirmations;do_close(true);assert(confirmations==before+1&&!decision);
 device_state.is_presence=true;device_state.presence_ticket++;authentication_presence_ui_poll();settle();physical_press++;lv_tick_inc(500);do_close(true);assert(decision);
 device_state.is_presence=true;device_state.presence_ticket++;authentication_presence_ui_poll();assert(msgbox_is_owned(decide));device_state.is_presence=false;before=confirmations;authentication_presence_ui_poll();assert(!msgbox_is_open()&&confirmations==before);
 device_state.owner=AUTH_SERVICE_CONSOLE;device_state.is_presence=true;device_state.presence_ticket++;authentication_presence_ui_poll();assert(msgbox_is_owned(decide));physical_press++;lv_tick_inc(500);do_close(true);assert(decision);
 unsigned total=0;
 for(unsigned fault=0;fault<=total;fault++){
  modal_fail_at=fault;modal_allocations=0;msgbox_open_ex(NULL,"Confirmation","Approve","Reject",decide,false);
  if(!fault){total=modal_allocations;assert(msgbox_is_open());msgbox_close();settle();}
  else assert(!msgbox_is_open());
 }
 modal_fail_at=0;fail_timer=true;msgbox_open_ex(NULL,"Confirmation","Approve","Reject",decide,false);assert(!msgbox_is_open());fail_timer=false;
 lv_obj_delete(origin);s_screen=NULL;

 lv_deinit();puts("PASS: production authentication UI, password/create/cancel, live TOTP, explicit HOTP, physical presence, context return, timers and both orientations/themes");
}
"""
# The C fixture uses raw strings; preserve normal C newline escapes.
source = WORK / "test.c"
source.write_text(NOTICE + code)
includes=[WORK, BASE, UI / "include", ROOT / "common/metadata", ROOT / "firmware_p4/components/Service/sys_time/include", UI / "screens/settings/include", UI / "screens/hid/include", ROOT / "firmware_p4/components/Service/authenticator/include"]
includes += [UI / "components" / folder / "include" for folder in ("menu_component","toggle","intensity_bar","button","file_icon","chrome","message_box")]
includes += [ROOT / "firmware_p4/managed_components/lvgl__lvgl", ROOT / "firmware_p4/managed_components/lvgl__lvgl/src"]
command=[os.environ.get("CC","cc"),"-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE",*["-I"+str(path) for path in includes],str(source),str(BASE / "build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK / "test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK / "test")],cwd=WORK,check=True,timeout=30)
for path in WORK.glob("*.ppm"):
    path.with_suffix(".ppm.license").write_text(NOTICE)
    Image.open(path).save(path.with_suffix(".png"))
    path.with_suffix(".png.license").write_text(NOTICE)
print("Real LVGL authentication renders:",WORK)
