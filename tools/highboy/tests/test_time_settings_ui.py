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

"""Render and exercise the production Date & time screen with real LVGL."""
from pathlib import Path
import json
import os
import subprocess
import sys
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "time-settings"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/settings/time_settings_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)


for name in ("st7789.h", "assets_manager.h", "led_control.h", "ui_manager.h", "header_ui.h",
             "lv_port_indev.h", "tos_config.h", "haptic.h", "ui_feedback.h", "notify_ui.h"):
    write(name, "")
write("esp_err.h", """typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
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
#include "time_sync.h"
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
static unsigned errors,saves,syncs,reloads,manuals,transitions;
static bool reject_request;
static time_sync_snapshot_t clock_state;
static time_sync_preferences_t last_preferences;
static time_t manual_epoch;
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
esp_err_t time_sync_start(void){return ESP_OK;}
void time_sync_snapshot(time_sync_snapshot_t *out){*out=clock_state;}
esp_err_t time_sync_save(const time_sync_preferences_t *preferences,uint32_t *ticket){
 if(reject_request)return ESP_ERR_INVALID_STATE;last_preferences=*preferences;*ticket=++clock_state.ticket;++saves;clock_state.is_busy=true;return ESP_OK;
}
esp_err_t time_sync_request(uint32_t *ticket){*ticket=++clock_state.ticket;++syncs;clock_state.is_busy=true;return ESP_OK;}
esp_err_t time_sync_reload(uint32_t *ticket){*ticket=++clock_state.ticket;++reloads;return ESP_OK;}
esp_err_t time_sync_manual(time_t epoch,uint32_t *ticket){manual_epoch=epoch;*ticket=++clock_state.ticket;++manuals;clock_state.is_busy=true;return ESP_OK;}
time_t sys_time_now(void){return 1900000000;}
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
code += f'#include "{UI / "screens/settings/time_settings_ui.c"}"\n#undef lv_timer_create\n'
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
static void ready(void){
 clock_state=(time_sync_snapshot_t){.is_ready=true,.is_connected=true,.is_synchronized=true,
 .preferences={.is_automatic=true,.region=1,.zone=1}};
 strcpy(clock_state.local_time,"2030-03-17 14:46:40");
}
int main(void){
 lv_init();lv_display_t *display=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
"""
palettes = list(json.loads((ROOT / "firmware_p4/assets/config/screen/screen_themes.conf").read_text()).values())
code += "ui_theme_t palettes[]={" + ",".join("{" + ",".join(f".{key}=lv_color_hex({value})" for key,value in theme.items() if key!="icon_coverflow") + ",.text_secondary=lv_color_hex(0x999999)}" for theme in palettes[:2]) + "};\n"
code += r"""
 for(unsigned wide=0;wide<2;wide++)for(unsigned palette=0;palette<3;palette++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);current_theme=palettes[palette%2];
  if(palette==2){current_theme.screen_base=lv_color_hex(0xf4f6fa);current_theme.bg_primary=lv_color_hex(0xffffff);
   current_theme.bg_secondary=lv_color_hex(0xe5eafa);current_theme.bg_item_top=lv_color_hex(0xffffff);current_theme.bg_item_bot=lv_color_hex(0xe5eafa);
   current_theme.text_main=lv_color_hex(0x101828);current_theme.text_secondary=lv_color_hex(0x344054);current_theme.border_accent=lv_color_hex(0x344caa);}
  ready();current_screen=SCREEN_TIME;ui_time_open();assert(s_is_ready&&s_page==PAGE_MAIN&&s_menu.item_count==6);
  assert(!strcmp(lv_label_get_text(s_clock),"14:46:40"));
  lv_obj_update_layout(s_screen);inside(s_clock,lv_obj_get_parent(s_clock));inside(s_status,lv_obj_get_parent(s_status));inside(s_menu.footer,s_screen);
  snapshot("clock",wide,palette);
  strcpy(clock_state.local_time,"2030-03-17 14:46:41");refresh(s_timer);assert(!strcmp(lv_label_get_text(s_clock),"14:46:41"));
  choose(ACTION_REGION);assert(s_page==PAGE_REGION&&s_menu.item_count==7);
  key(INPUT_BTN_DOWN);key(INPUT_BTN_DOWN);key(INPUT_BTN_OK);assert(s_page==PAGE_MAIN&&last_preferences.region==2&&clock_state.is_busy);
  ready();refresh(s_timer);choose(ACTION_ZONE);assert(s_page==PAGE_ZONE&&s_menu.item_count==8);
  for(int i=1;i<s_menu.item_count;i++)key(INPUT_BTN_DOWN);
  lv_obj_update_layout(s_screen);inside(s_menu.items[s_menu.selected],s_menu.items_cont);snapshot("zones",wide,palette);
  key(INPUT_BTN_BACK);assert(s_page==PAGE_MAIN&&s_menu.selected==ACTION_ZONE);
  choose(ACTION_MANUAL);assert(s_page==PAGE_MANUAL);lv_obj_update_layout(s_screen);
  for(unsigned i=0;i<FIELD_COUNT;i++)inside(s_fields[i],s_screen);inside(s_save,s_screen);
  snapshot("manual",wide,palette);
  lv_obj_t *card=lv_obj_get_parent(lv_obj_get_parent(s_fields[0]));
  assert(lv_obj_get_y(card)>=UI_CHROME_HEADER_H);
  assert(lv_obj_get_y(card)+lv_obj_get_height(card)<=ui_screen_h()-UI_CHROME_FOOTER_H);
  assert(lv_color_eq(lv_obj_get_style_text_color(s_wkday,0),current_theme.text_secondary));
  struct tm saved=s_tm;
  for(int field=0;field<FIELD_COUNT;field++){s_focus=field;field_adjust(1);update_display();lv_obj_update_layout(s_screen);inside(card,s_screen);}
  s_tm=(struct tm){.tm_year=128,.tm_mon=1,.tm_mday=29};s_focus=FIELD_YEAR;field_adjust(1);assert(s_tm.tm_mday==28);
  s_tm=saved;update_display();
  int minute=s_tm.tm_min;lv_obj_send_event(s_fields[FIELD_MIN],LV_EVENT_SHORT_CLICKED,NULL);assert(s_tm.tm_min==(minute+1)%60);
  lv_obj_send_event(s_minus,LV_EVENT_SHORT_CLICKED,NULL);assert(s_tm.tm_min==minute);
  setenv("TZ","IST-5:30",1);tzset();unsigned before=manuals;lv_obj_send_event(s_save,LV_EVENT_SHORT_CLICKED,NULL);
  assert(manuals==before+1&&manual_epoch==1900000000-1900000000%60&&s_page==PAGE_MAIN);
  ready();refresh(s_timer);clock_state.is_synchronized=false;clock_state.is_connected=false;refresh(s_timer);
  assert(strstr(lv_label_get_text(s_status),"Wi-Fi"));snapshot("offline",wide,palette);
  clock_state.is_busy=true;before=saves;choose(ACTION_AUTO);assert(saves==before);
  key(INPUT_BTN_BACK);assert(last_screen==SCREEN_SETTINGS);ui_time_close();assert(!s_timer&&!s_is_ready);lv_obj_delete(s_screen);
 }
 ready();current_screen=SCREEN_TIME;ui_time_set_return(SCREEN_HID_MENU);ui_time_open();key(INPUT_BTN_BACK);assert(last_screen==SCREEN_HID_MENU);ui_time_close();lv_obj_delete(s_screen);
 current_screen=SCREEN_TIME;ui_time_open();key(INPUT_BTN_BACK);assert(last_screen==SCREEN_SETTINGS);ui_time_close();lv_obj_delete(s_screen);
 fail_timer=true;current_screen=SCREEN_TIME;unsigned before=errors;ui_time_open();assert(!s_is_ready&&!s_timer&&errors==before+1);key(INPUT_BTN_BACK);assert(last_screen==SCREEN_SETTINGS);lv_obj_delete(s_screen);fail_timer=false;
 for(unsigned i=0;i<20;i++){current_screen=SCREEN_TIME;ui_time_open();ui_time_close();lv_obj_delete(s_screen);assert(!s_screen&&!s_timer);}
 lv_deinit();puts("PASS: production clock UI live updates, region/zone selection, UTC edits, Back context, busy/error/exit, both orientations/themes and timer teardown");
}
"""
# The C fixture uses raw strings; preserve normal C newline escapes.
source = WORK / "test.c"
source.write_text(NOTICE + code)
includes=[WORK, BASE, UI / "include", ROOT / "common/metadata", ROOT / "firmware_p4/components/Service/sys_time/include", UI / "screens/settings/include"]
includes += [UI / "components" / folder / "include" for folder in ("menu_component","toggle","intensity_bar","button","file_icon","chrome")]
includes += [ROOT / "firmware_p4/managed_components/lvgl__lvgl", ROOT / "firmware_p4/managed_components/lvgl__lvgl/src"]
command=[os.environ.get("CC","cc"),"-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE",*["-I"+str(path) for path in includes],str(source),str(BASE / "build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK / "test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK / "test")],cwd=WORK,check=True,timeout=30)
for path in WORK.glob("*.ppm"):
    path.with_suffix(".ppm.license").write_text(NOTICE)
    Image.open(path).save(path.with_suffix(".png"))
    path.with_suffix(".png.license").write_text(NOTICE)
print("Real LVGL clock renders:",WORK)
