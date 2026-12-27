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

"""Production hotspot/portal screens with real LVGL; radio, tasks, storage and header telemetry faked."""
from pathlib import Path
import os
import subprocess
import sys

from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "wifi-portal"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/wifi/wifi_evil_twin_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)


for name in ("st7789.h", "assets_manager.h", "led_control.h", "ui_manager.h",
             "header_ui.h", "ui_feedback.h", "esp_timer.h", "waves_ui.h",
             "tos_path.h", "freertos/task.h", "freertos/idf_additions.h"):
    write(name, "")
write("esp_attr.h", "#define EXT_RAM_BSS_ATTR\n")
write("esp_err.h", """
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_TIMEOUT 0x107
""")
write("esp_log.h", """
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
""")
write("esp_heap_caps.h", """
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void *heap_caps_malloc(size_t size, int caps) {(void)caps; return malloc(size);}
static void *heap_caps_calloc(size_t count,size_t size,int caps) {(void)caps;return calloc(count,size);}
static void heap_caps_free(void *p) {free(p);}
""")
write("freertos/FreeRTOS.h", """
typedef unsigned TickType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) do {assert(!*(lock)); *(lock)=1;} while(0)
#define portEXIT_CRITICAL(lock) do {assert(*(lock)); *(lock)=0;} while(0)
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
""")
write("sys_prio.h", "#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n")
write("spi_protocol.h", """
#define SPI_WIFI_EVIL_TWIN_BSSID_LEN 6
#define SPI_WIFI_EVIL_TWIN_TMPL_ALL 2
#define SPI_WIFI_EVIL_TWIN_TMPL_INDEX 0
#define SPI_WIFI_EVIL_TWIN_TMPL_THANKS 1
#define SPI_WIFI_BAND_DUAL 0
#define SPI_WIFI_BAND_2G 1
#define SPI_WIFI_BAND_5G 2
#define SPI_WIFI_SCAN_FIELD_UNKNOWN UINT8_MAX
""")
write("tos_storage_paths.h", '#define TOS_PATH_CAPTIVE_TMPL "/fixture/templates"\n')
write("keyboard_ui.h", """
enum {KEYBOARD_TEXT};
typedef struct {const char *title,*initial;unsigned max_chars,min_chars;int mode;} keyboard_config_t;
static void keyboard_open_config(const keyboard_config_t *,void (*)(const char *,void *),void *);
""")
write("wifi_service.h", """
#include <stdint.h>
typedef enum {WIFI_AUTH_OPEN,WIFI_AUTH_WEP,WIFI_AUTH_WPA_PSK,WIFI_AUTH_WPA2_PSK,
WIFI_AUTH_WPA_WPA2_PSK,WIFI_AUTH_WPA2_ENTERPRISE,WIFI_AUTH_WPA3_PSK,WIFI_AUTH_WPA2_WPA3_PSK,
WIFI_AUTH_WPA3_ENT_192,WIFI_AUTH_OWE} wifi_auth_mode_t;
typedef enum {WIFI_CIPHER_TYPE_NONE,WIFI_CIPHER_TYPE_WEP40,WIFI_CIPHER_TYPE_WEP104,WIFI_CIPHER_TYPE_TKIP,WIFI_CIPHER_TYPE_CCMP,WIFI_CIPHER_TYPE_TKIP_CCMP,WIFI_CIPHER_TYPE_GCMP,WIFI_CIPHER_TYPE_GCMP256} wifi_cipher_type_t;
typedef struct {uint8_t ssid[33], bssid[6], primary; int8_t rssi; wifi_auth_mode_t authmode;
wifi_cipher_type_t pairwise_cipher,group_cipher;bool wps,phy_11a,phy_11b,phy_11g,phy_11n,phy_11ac,phy_11ax;struct{char cc[3];}country;} wifi_ap_record_t;
""")

COMMON = r"""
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
#include "keyboard_ui.h"
#include "freertos/FreeRTOS.h"
#include "evil_twin.h"
#include "wifi_live_scan_ui.h"
#include "wifi_ap_inspect.h"
#include "wifi_hotspot_preset.h"
ui_theme_t current_theme;
enum {SCREEN_WIFI_MENU, SCREEN_WIFI_HOTSPOT, SCREEN_WIFI_ETHERNET,
      SCREEN_WIFI_EVIL_TWIN, SCREEN_WIFI_COMMON_PORTAL};
typedef int screen_id_t;
enum {INPUT_ACTION_PRESS, INPUT_ACTION_REPEAT, INPUT_ACTION_RELEASE, INPUT_ACTION_LONG_PRESS};
enum {INPUT_BTN_OK, INPUT_BTN_BACK, INPUT_BTN_UP, INPUT_BTN_DOWN, INPUT_BTN_LEFT, INPUT_BTN_RIGHT};
typedef struct {int action,button;} input_event_t;
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
static void (*handler)(const input_event_t *,void *);
static void (*close_hook)(void);
static int current_screen,last_screen,errors;
static bool fail_task,fail_timer,radio_online,fail_save,fail_start,fail_metrics;
static unsigned starts,stops,task_deletes,allocations,fail_at,mac_reads;
static bool fail_mac;
static uint8_t fixture_ap_mac[6]={2,0x11,0x22,0x33,0x44,0x48};
static void (*pending_task)(void *);
static void *pending_arg;
static void (*async_callbacks[32])(void *);
static void *async_contexts[32];
static unsigned async_count;
static void delay_hook(void);
static void ui_input_set_screen_handler(void (*fn)(const input_event_t *,void *),void *ctx){assert(!ctx);handler=fn;}
static int ui_current_screen(void){return current_screen;}
static void ui_switch_screen(int next){if(close_hook)close_hook();last_screen=current_screen=next;}
static void ui_async_call(void (*fn)(void *),void *ctx){assert(async_count<32);async_callbacks[async_count]=fn;async_contexts[async_count++]=ctx;}
static void drain(void){while(async_count){void (*fn)(void *)=async_callbacks[0];void *ctx=async_contexts[0];--async_count;memmove(async_callbacks,async_callbacks+1,async_count*sizeof(*async_callbacks));memmove(async_contexts,async_contexts+1,async_count*sizeof(*async_contexts));fn(ctx);}}
static void ui_screen_load(lv_obj_t *screen){lv_screen_load(screen);}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen){*slot=screen;lv_screen_load(screen);}
static void led_signal_error(void){++errors;}
static void led_signal_info(void){}
static void ui_feedback(int n){(void)n;}
static lv_image_dsc_t *assets_get(const char *path){(void)path;return NULL;}
static void header_ui_create(lv_obj_t *p){(void)p;}
static void header_ui_create_snapshot(lv_obj_t *p){(void)p;}
static const char *esp_err_to_name(esp_err_t e){(void)e;return "fixture";}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int size,void *arg,int prio,void *handle,int core){
 (void)name;(void)size;(void)prio;(void)handle;assert(core==0);
 if(fail_task)return 0;assert(!pending_task);pending_task=fn;pending_arg=arg;return pdPASS;
}
static int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,int size,void *arg,int prio,void *handle,int core,int caps){
 assert(caps==1);return xTaskCreatePinnedToCore(fn,name,size,arg,prio,handle,core);
}
static void vTaskDelete(void *handle){assert(!handle);++task_deletes;}
static void vTaskDeleteWithCaps(void *handle){vTaskDelete(handle);}
static void vTaskDelay(TickType_t ticks){assert(ticks);delay_hook();}
static void run_task(void){assert(pending_task);void (*fn)(void *)=pending_task;void *arg=pending_arg;pending_task=NULL;fn(arg);drain();}
static esp_err_t wifi_service_save_ap_config(const char *ssid,const char *password,int count,const char *ip,bool enabled){
 assert(ssid&&password&&count==8&&ip&&enabled);++starts;if(fail_start)return ESP_FAIL;radio_online=true;return ESP_OK;
}
static esp_err_t wifi_service_set_enabled(bool enabled){assert(!enabled);++stops;radio_online=false;return ESP_OK;}
static void keyboard_open_config(const keyboard_config_t *cfg,void (*fn)(const char *,void *),void *ctx){assert(cfg);fn("LAB_WIFI",ctx);}
static wifi_live_scan_status_t scan_status;
static unsigned scan_stops,scan_resumes;
static esp_err_t scan_start_error;
static wifi_ap_record_t scan_records[2];
static int64_t esp_timer_get_time(void){return (int64_t)lv_tick_get()*1000;}
esp_err_t wifi_live_scan_start(uint8_t band){(void)band;if(scan_start_error)return scan_start_error;scan_status=(wifi_live_scan_status_t){.is_running=true};return ESP_OK;}
esp_err_t wifi_live_scan_resume(void){assert(!scan_status.is_running);++scan_resumes;scan_status.is_running=true;return ESP_OK;}
void wifi_live_scan_stop(void){++scan_stops;}
void wifi_live_scan_get_status(wifi_live_scan_status_t *out){*out=scan_status;}
esp_err_t wifi_live_scan_get_entry(uint16_t i,wifi_ap_record_t *ap,wifi_live_scan_observation_t *stats){
 if(i>=scan_status.count)return ESP_ERR_NOT_FOUND;assert(i<2);*ap=scan_records[i];*stats=(wifi_live_scan_observation_t){0};return ESP_OK;
}
esp_err_t wifi_ap_inspect_start(const wifi_ap_record_t *ap){(void)ap;return ESP_ERR_INVALID_STATE;}
esp_err_t wifi_ap_inspect_save(const wifi_ap_record_t *ap,const wifi_live_scan_observation_t *stats){(void)ap;(void)stats;return ESP_ERR_INVALID_STATE;}
void wifi_ap_inspect_stop(void){}
bool wifi_ap_inspect_is_busy(void){return false;}
void wifi_ap_inspect_snapshot(wifi_ap_inspect_snapshot_t *out){*out=(wifi_ap_inspect_snapshot_t){0};}
static esp_err_t tos_path_join(const char *a,const char *b,char *out,size_t size){int n=snprintf(out,size,"%s/%s",a,b);return n>=0&&(size_t)n<size?ESP_OK:ESP_ERR_INVALID_ARG;}
static void waves_create(lv_obj_t *p,int align,int x,int y,const char *symbol,const char *path){(void)p;(void)align;(void)x;(void)y;(void)symbol;(void)path;}
void evil_twin_catalog_free(evil_twin_template_catalog_t *catalog){memset(catalog,0,sizeof(*catalog));}
esp_err_t evil_twin_catalog_load_with_options(const evil_twin_catalog_options_t *options,evil_twin_template_catalog_t *out){assert(options&&out);return ESP_ERR_NOT_FOUND;}
bool evil_twin_clear_templates(uint8_t slot){(void)slot;return true;}
bool evil_twin_upload_template_slot(const char *path,uint8_t slot){assert(path);(void)slot;return true;}
void evil_twin_reset_submissions(void){}
void evil_twin_start_attack_with_bssid_channel(const char *ssid,const uint8_t *bssid,uint8_t channel){assert(ssid);(void)bssid;(void)channel;++starts;radio_online=true;}
void evil_twin_stop_attack(void){++stops;radio_online=false;}
bool evil_twin_is_hotspot_active(void){return radio_online;}
esp_err_t evil_twin_get_hotspot_mac(uint8_t mac[6]){++mac_reads;if(fail_mac){memset(mac,0xee,6);return ESP_FAIL;}memcpy(mac,fixture_ap_mac,6);return ESP_OK;}
esp_err_t evil_twin_get_hotspot_client_count(uint8_t *count){*count=3;return fail_metrics?ESP_FAIL:ESP_OK;}
size_t evil_twin_get_submission_count(void){return 1;}
esp_err_t evil_twin_get_submission(size_t index,char *out,size_t size){assert(index==0);snprintf(out,size,"{\"device\":\"bench-03\",\"note\":\"Teste de bancada\"}");return ESP_OK;}
esp_err_t evil_twin_save_submission(const char *value){assert(value);return fail_save?ESP_FAIL:ESP_OK;}
static lv_group_t *main_group;
"""

COMPONENTS = (
    "button/control_glyphs", "button/control_skin_ui", "scroll/ui_scroll",
    "file_icon/file_icon_ui", "list/ui_list", "toggle/toggle_ui",
    "intensity_bar/intensity_bar_ui", "chrome/ui_chrome", "menu_component/menu_component_ui",
)
for component in COMPONENTS:
    path = UI / "components" / (component + ".c")
    COMMON += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
COMMON += '#define TAG fixture_button_tag\n#define refresh button_refresh\n'
COMMON += f'#include "{UI / "components/button/button_ui.c"}"\n'
COMMON += '#undef refresh\n#undef TAG\n'
# Keep the real browser in this fixture; namespace only file-local symbols that
# collide with the parent screens included in the same translation unit.
LIVE_ALIASES = ("s_screen", "s_state", "s_timer", "s_actions", "s_selected", "refresh", "TAG")
for symbol in LIVE_ALIASES:
    COMMON += f"#define {symbol} live_{symbol}\n"
COMMON += f'#include "{UI / "screens/wifi/wifi_live_scan_ui.c"}"\n'
for symbol in LIVE_ALIASES:
    COMMON += f"#undef {symbol}\n"
COMMON += r"""
static lv_obj_t *fault_screen(void){return ++allocations==fail_at?NULL:ui_chrome_screen_create();}
static lv_obj_t *fault_header(lv_obj_t *p,const char *t,const char *i){return ++allocations==fail_at?NULL:ui_chrome_header(p,t,i);}
static lv_obj_t *fault_footer(lv_obj_t *p,const char *t){return ++allocations==fail_at?NULL:ui_chrome_footer(p,t);}
static lv_obj_t *fault_card(lv_obj_t *p,int32_t w,int32_t h){return ++allocations==fail_at?NULL:control_skin_card_create(p,w,h);}
static button_ui_t fault_button(lv_obj_t *p,lv_coord_t w,lv_coord_t h,const char *t,const char *i,const lv_color_t *d){return ++allocations==fail_at?(button_ui_t){0}:button_ui_create(p,w,h,t,i,d);}
#define ui_chrome_screen_create fault_screen
#define ui_chrome_header fault_header
#define ui_chrome_footer fault_footer
#define control_skin_card_create fault_card
#define button_ui_create fault_button
static lv_obj_t *fault_obj(lv_obj_t *p){return ++allocations==fail_at?NULL:lv_obj_create(p);}
static lv_obj_t *fault_label(lv_obj_t *p){return ++allocations==fail_at?NULL:lv_label_create(p);}
static lv_timer_t *fault_timer(lv_timer_cb_t fn,uint32_t period,void *ctx){return fail_timer?NULL:lv_timer_create(fn,period,ctx);}
#define lv_obj_create fault_obj
#define lv_label_create fault_label
#define lv_timer_create fault_timer
"""

HELPERS = r"""
#undef ui_chrome_screen_create
#undef ui_chrome_header
#undef ui_chrome_footer
#undef control_skin_card_create
#undef button_ui_create
#undef lv_obj_create
#undef lv_label_create
#undef lv_timer_create
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *buffer){(void)area;(void)buffer;lv_display_flush_ready(display);}
static void settle(void){lv_tick_inc(500);lv_timer_handler();if(lv_screen_active())lv_obj_update_layout(lv_screen_active());}
static void key(int button){handler(&(input_event_t){.action=INPUT_ACTION_PRESS,.button=button},NULL);if(s_screen||live_s_screen)settle();}
static void inside(lv_obj_t *child,lv_obj_t *parent){
 lv_area_t a,b;lv_obj_get_coords(child,&a);lv_obj_get_coords(parent,&b);
 if(a.x1<b.x1||a.x2>b.x2||a.y1<b.y1||a.y2>b.y2)fprintf(stderr,"outside [%d,%d,%d,%d] of [%d,%d,%d,%d]\n",a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
 assert(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2);
}
static void snapshot(const char *name,int wide,int palette){
 lv_obj_t *root=lv_screen_active();lv_obj_update_layout(root);lv_draw_buf_t *shot=lv_snapshot_take(root,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[128];snprintf(path,sizeof(path),"%s-%d-%d.ppm",name,wide,palette);FILE *file=fopen(path,"wb");assert(file);
 fprintf(file,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;++y)for(unsigned x=0;x<shot->header.w;++x){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,file)==3);
 }
 assert(!fclose(file));lv_draw_buf_destroy(shot);
}
static void palette(int index){
 bool light=index==1;
 current_theme=(ui_theme_t){
 .screen_base=lv_color_hex(light?0xffffff:0),.bg_primary=lv_color_hex(light?0xf5f5f5:0),
 .bg_secondary=lv_color_hex(light?0xeeeeee:0x171719),
 .bg_item_top=lv_color_hex(light?0xeeeeee:0x252527),.bg_item_bot=lv_color_hex(light?0xdddddd:0x151517),
 .text_main=lv_color_hex(light?0x101010:0xffffff),.text_secondary=lv_color_hex(light?0x404040:0xbcbcc5),
 .border_selected=lv_color_hex(index==2?0x26bbc4:light?0x6d36ac:0xc89aef),
 .border_accent=lv_color_hex(index==2?0x26bbc4:0x834ec6),.border_interface=lv_color_hex(light?0xaaaaaa:0x444448),
 .border_inactive=lv_color_hex(light?0x777777:0x555555)};
}
static void dispose(void){
 close_hook();if(pending_task)run_task();drain();
 lv_obj_t *old=lv_screen_active();lv_screen_load(lv_obj_create(NULL));if(old)lv_obj_delete(old);
 assert(!s_screen);
}
static lv_display_t *setup(void){
 lv_init();lv_display_t *display=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(display,flush);ui_chrome_set_status_enabled(false);return display;
}
"""

HOTSPOT = r"""
static void delay_hook(void){}
int main(void){
 lv_display_t *display=setup();close_hook=ui_wifi_hotspot_stop;
 for(int wide=0;wide<2;++wide)for(int color=0;color<3;++color){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);palette(color);
  current_screen=SCREEN_WIFI_HOTSPOT;ui_wifi_hotspot_open();settle();assert(s_is_view_ready&&s_timer);
  inside(s_body,s_screen);for(unsigned i=0;i<lv_obj_get_child_count(s_body);++i)inside(lv_obj_get_child(s_body,i),s_body);
  snapshot("hotspot-offline",wide,color);unsigned before=starts;key(INPUT_BTN_OK);assert(pending_task);
  key(INPUT_BTN_OK);assert(starts==before);run_task();refresh(NULL);assert(!strcmp(lv_label_get_text(s_status),"Online"));
  snapshot("hotspot-online",wide,color);key(INPUT_BTN_UP);assert(s_selected==WIFI_HOTSPOT_ACTION_ETHERNET);
  key(INPUT_BTN_OK);assert(last_screen==SCREEN_WIFI_ETHERNET);dispose();
  current_screen=SCREEN_WIFI_HOTSPOT;ui_wifi_hotspot_open();lv_obj_send_event(s_actions[0].obj,LV_EVENT_CLICKED,NULL);run_task();
  key(INPUT_BTN_BACK);assert(last_screen==SCREEN_WIFI_MENU);dispose();
  fail_start=true;ui_wifi_hotspot_open();key(INPUT_BTN_OK);run_task();refresh(NULL);
  assert(!strcmp(lv_label_get_text(s_status),"Failed - retry"));snapshot("hotspot-error",wide,color);fail_start=false;dispose();
 }
 palette(0);fail_timer=true;ui_wifi_hotspot_open();assert(!s_timer);unsigned before=starts;key(INPUT_BTN_OK);assert(!pending_task&&starts==before);key(INPUT_BTN_BACK);dispose();fail_timer=false;
 fail_task=true;ui_wifi_hotspot_open();key(INPUT_BTN_OK);assert(!pending_task);assert(!strcmp(lv_label_get_text(s_status),"Failed - retry"));fail_task=false;dispose();
 allocations=0;ui_wifi_hotspot_open();unsigned view_allocations=allocations;dispose();
 for(unsigned n=1;n<=view_allocations;++n){allocations=0;fail_at=n;ui_wifi_hotspot_open();assert(!s_is_view_ready&&!s_timer);key(INPUT_BTN_OK);assert(!pending_task);key(INPUT_BTN_BACK);dispose();}
 fail_at=0;puts("PASS: hotspot real view, controls, state updates, failures, exit and reentry in both orientations and three palettes");
}
"""

PORTAL = r"""
static unsigned delays;
static void delay_hook(void){drain();assert(++delays<4);s_is_stop_requested=true;}
static void selected(void){
 current_screen=SCREEN_WIFI_EVIL_TWIN;s_has_pending_target=true;
 strcpy(s_target_ssid,"LAB_WIFI");s_target_channel=6;ui_wifi_evil_twin_open();settle();
}
int main(void){
 lv_display_t *display=setup();close_hook=ui_wifi_evil_twin_stop;
 for(int wide=0;wide<2;++wide){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);palette(0);selected();start_attack();settle();
  const uint8_t previous_mac[]={0x44,0xbd,0x8d,0xbf,0xce,0x49};
  const uint8_t actual_mac[]={0x48,0x51,0xcf,0x41,0x72,0x82};
  radio_online=true;memcpy(fixture_ap_mac,previous_mac,6);
  refresh_hotspot_metrics();refresh_attack_labels();
  assert(!strcmp(lv_label_get_text(s_mac_label),"44:BD:8D:BF:CE:49"));
  memcpy(fixture_ap_mac,actual_mac,6);refresh_hotspot_metrics();refresh_attack_labels();
  assert(!strcmp(lv_label_get_text(s_mac_label),"48:51:CF:41:72:82"));
  snapshot("portal-mac-updated",wide,0);
  fail_mac=true;refresh_hotspot_metrics();refresh_attack_labels();
  assert(!s_has_hotspot_mac&&!strcmp(lv_label_get_text(s_mac_label),"--:--:--:--:--:--"));
  fail_mac=false;refresh_hotspot_metrics();refresh_attack_labels();
  assert(!strcmp(lv_label_get_text(s_mac_label),"48:51:CF:41:72:82"));
  radio_online=false;unsigned reads=mac_reads;refresh_hotspot_metrics();refresh_attack_labels();
  assert(mac_reads==reads&&!s_has_hotspot_mac);
  dispose();
 }
 const uint8_t normal_mac[]={2,0x11,0x22,0x33,0x44,0x48};memcpy(fixture_ap_mac,normal_mac,6);

 for(int wide=0;wide<2;++wide){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);palette(0);
  current_screen=SCREEN_WIFI_EVIL_TWIN;ui_wifi_evil_twin_open();
  assert(live_s_screen&&live_s_timer&&s_is_scanning);unsigned before=scan_stops;
  settle();assert(live_s_screen&&live_s_timer&&s_is_scanning&&scan_stops==before);
  scan_records[0]=(wifi_ap_record_t){.ssid="LAB_OPEN",.bssid={2,1,2,3,4,5},.primary=6,.rssi=-40,.authmode=WIFI_AUTH_OPEN};
  scan_records[1]=(wifi_ap_record_t){.ssid="LAB_PRIVATE",.bssid={2,1,2,3,4,6},.primary=36,.rssi=-60,.authmode=WIFI_AUTH_WPA2_PSK};
  scan_status.count=2;settle();assert(s_count==2);
  key(INPUT_BTN_LEFT);assert(s_is_options);key(INPUT_BTN_OK);assert(s_filter==1&&s_count==1);
  key(INPUT_BTN_BACK);assert(!s_is_options&&live_s_timer);
  snapshot("portal-scan-filtered",wide,0);
  key(INPUT_BTN_RIGHT);assert(s_pause_requested);scan_status.is_running=false;settle();
  key(INPUT_BTN_RIGHT);assert(scan_status.is_running&&scan_resumes== (unsigned)wide+1);
  key(INPUT_BTN_BACK);assert(s_finish_requested&&live_s_timer);
  scan_status.is_running=false;settle();assert(last_screen==SCREEN_WIFI_MENU&&!live_s_timer&&!s_is_scanning);
  dispose();
  // Exercise the real selection callback and the builder dispatched by ui_manager.
  current_screen=SCREEN_WIFI_EVIL_TWIN;ui_wifi_evil_twin_open();settle();scan_status.count=2;settle();
  key(INPUT_BTN_DOWN);key(INPUT_BTN_OK);assert(s_is_detail);
  key(INPUT_BTN_OK);assert(s_connect_pending);scan_status.is_running=false;settle();drain();
  assert(s_has_pending_target&&last_screen==SCREEN_WIFI_EVIL_TWIN&&!live_s_timer);
  assert(!memcmp(s_target_bssid,scan_records[1].bssid,sizeof(s_target_bssid)));
  lv_obj_t *browser=lv_screen_active();ui_wifi_evil_twin_open();lv_obj_del_async(browser);settle();
  assert(s_state==ET_PICK_MODE&&s_is_view_ready&&!strcmp(s_target_ssid,"LAB_PRIVATE"));
  key(INPUT_BTN_BACK);assert(last_screen==SCREEN_WIFI_EVIL_TWIN&&!s_has_pending_target);
  ui_wifi_evil_twin_open();settle();assert(live_s_screen&&live_s_timer&&s_is_scanning);
  before=scan_stops;ui_wifi_evil_twin_stop();settle();
  assert(!live_s_timer&&!s_is_scanning&&scan_stops==before+1);dispose();scan_status.is_running=false;
  // BACK before the outgoing placeholder deletion remains active until the worker drains.
  current_screen=SCREEN_WIFI_EVIL_TWIN;ui_wifi_evil_twin_open();before=scan_stops;
  key(INPUT_BTN_BACK);scan_status.is_running=false;settle();
  assert(last_screen==SCREEN_WIFI_MENU&&!live_s_timer&&!s_is_scanning&&scan_stops==before+2);dispose();
  // A rejected scan keeps the placeholder owned until its error navigation closes it.
  scan_start_error=ESP_ERR_INVALID_STATE;current_screen=SCREEN_WIFI_EVIL_TWIN;before=scan_stops;
  ui_wifi_evil_twin_open();assert(s_screen&&!live_s_timer&&!s_is_scanning);drain();
  assert(last_screen==SCREEN_WIFI_MENU&&scan_stops==before);dispose();scan_start_error=ESP_OK;
 }
 selected();start_attack();assert(pending_task);unsigned before=starts;
 lv_obj_t *owned=s_screen;lv_screen_load(lv_obj_create(NULL));lv_obj_delete(owned);
 assert(s_is_stop_requested&&!s_screen);run_task();assert(starts==before);dispose();

 for(int wide=0;wide<2;++wide)for(int color=0;color<3;++color){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);palette(color);selected();
  assert(s_state==ET_PICK_MODE&&s_is_view_ready);inside(s_panel_body,s_screen);
  for(unsigned i=0;i<lv_obj_get_child_count(s_panel_body);++i)inside(lv_obj_get_child(s_panel_body,i),s_panel_body);
  snapshot("portal-template",wide,color);key(INPUT_BTN_DOWN);assert(s_mode_selection==ET_MODE_CUSTOM);
  key(INPUT_BTN_OK);assert(s_state==ET_LOADING_TEMPLATES&&pending_task);run_task();assert(s_state==ET_PICK_INDEX);
  key(INPUT_BTN_BACK);assert(s_state==ET_PICK_MODE&&s_mode_selection==ET_MODE_CUSTOM);
  key(INPUT_BTN_UP);assert(s_mode_selection==ET_MODE_DEFAULT);unsigned before=starts;
  lv_obj_send_event(s_mode_cards[0],LV_EVENT_CLICKED,NULL);assert(s_state==ET_ATTACK&&s_is_view_ready&&pending_task);
  assert(starts==before);snapshot("portal-starting",wide,color);delays=0;run_task();assert(starts==before+1);
  s_hotspot_active=true;s_is_captured=true;s_saved_submission_count=1;s_has_hotspot_client_count=true;s_hotspot_client_count=3;
  copy_preview("{\"device\":\"bench-03\",\"note\":\"Teste de bancada\"}");refresh_attack_labels();settle();
  assert(strstr(lv_label_get_text(s_result_label),"bench-03"));assert(!strcmp(lv_label_get_text(s_submission_label),"1"));
  assert(!strcmp(lv_label_get_text(s_mac_label),"02:11:22:33:44:48"));
  inside(s_stop_button.obj,s_panel_body);inside(s_dashboard_body,s_panel_body);inside(s_clients_label,s_panel_body);
  assert(!strcmp(lv_label_get_text(s_ssid_label),"LAB_WIFI"));
  inside(s_ssid_label,s_panel_body);inside(s_mac_label,s_panel_body);
  assert(lv_obj_get_height(s_ssid_label)>=lv_font_get_line_height(&lv_font_montserrat_16));
  assert(!strcmp(lv_label_get_text(lv_obj_get_child(lv_obj_get_child(s_screen,0),0)),"EVIL TWIN"));
  snapshot("portal-submit",wide,color);
  uint32_t generation=s_attack_gen;lv_label_set_text(s_status_label,"sentinel");
  attack_status_cb((void *)(uintptr_t)(generation-1));submission_ready_cb((void *)(uintptr_t)(generation-1));
  assert(!strcmp(lv_label_get_text(s_status_label),"sentinel"));
  attack_status_cb((void *)(uintptr_t)generation);assert(!strcmp(lv_label_get_text(s_status_label),"Active"));
  s_saved_submission_count=UINT32_MAX;s_hotspot_client_count=UINT8_MAX;refresh_attack_labels();settle();
  assert(!strcmp(lv_label_get_text(s_submission_label),"4294967295"));
  lv_area_t clients,caption;lv_obj_get_coords(s_clients_label,&clients);lv_obj_get_coords(s_clients_caption_label,&caption);
  assert(clients.x2<caption.x1||clients.y2<caption.y1);
  inside(s_submission_label,s_panel_body);snapshot("portal-limits",wide,color);
  char long_json[512];memset(long_json,'x',sizeof(long_json)-1);long_json[sizeof(long_json)-1]=0;copy_preview(long_json);refresh_attack_labels();settle();
  assert(strlen(s_preview_text)==ET_PREVIEW_LEN-1);assert(strstr(s_preview_text,"..."));
  key(INPUT_BTN_DOWN);assert(lv_obj_get_scroll_y(s_dashboard_body)>0);int32_t scroll=lv_obj_get_scroll_y(s_dashboard_body);
  refresh_attack_labels();settle();assert(lv_obj_get_scroll_y(s_dashboard_body)==scroll);
  for(unsigned i=0;i<20;++i)key(INPUT_BTN_DOWN);
  assert(lv_obj_get_scroll_bottom(s_dashboard_body)==0);key(INPUT_BTN_UP);assert(lv_obj_get_scroll_bottom(s_dashboard_body)>0);
  memset(long_json,'a',219);long_json[219]=(char)0xc3;long_json[220]=(char)0xa7;
  memset(long_json+221,'b',290);long_json[511]=0;copy_preview(long_json);
  assert(strlen(s_preview_text)==222&&!strcmp(s_preview_text+219,"..."));
  copy_preview(NULL);copy_preview("");assert(strlen(s_preview_text)==222);
  copy_preview("{\"note\":\"ação\"}");refresh_attack_labels();settle();assert(lv_obj_get_scroll_y(s_dashboard_body)==0);
  set_attack_state("Save failed","Could not save response to SD. Retrying.",true);refresh_attack_labels();settle();
  assert(strstr(lv_label_get_text(s_result_label),"Could not save"));assert(strstr(lv_label_get_text(s_result_label),"ação"));snapshot("portal-error",wide,color);
  memset(s_target_ssid,'W',sizeof(s_target_ssid)-1);s_target_ssid[sizeof(s_target_ssid)-1]=0;
  palette((color+1)%3);build_screen();settle();inside(s_ssid_label,s_panel_body);
  assert(lv_label_get_long_mode(s_ssid_label)==LV_LABEL_LONG_SCROLL_CIRCULAR);
  assert(strstr(lv_label_get_text(s_result_label),"ação"));
  assert(lv_color_eq(lv_obj_get_style_text_color(s_result_label,0),current_theme.text_main));
  lv_obj_send_event(s_stop_button.obj,LV_EVENT_CLICKED,NULL);assert(last_screen==SCREEN_WIFI_MENU);
  attack_status_cb(NULL);submission_ready_cb(NULL);dispose();
  selected();key(INPUT_BTN_OK);assert(pending_task);key(INPUT_BTN_BACK);before=starts;delays=0;run_task();assert(starts==before);dispose();
  current_screen=SCREEN_WIFI_COMMON_PORTAL;ui_wifi_common_portal_open();key(INPUT_BTN_OK);assert(s_state==ET_PICK_MODE);
  key(INPUT_BTN_BACK);assert(s_state==ET_ENTER_SSID);dispose();
 }
 palette(0);fail_task=true;selected();key(INPUT_BTN_OK);assert(!pending_task&&s_is_error);key(INPUT_BTN_BACK);dispose();fail_task=false;
 selected();allocations=0;start_attack();unsigned dashboard_allocations=allocations;dispose();
 for(unsigned n=1;n<=dashboard_allocations;++n){
  selected();allocations=0;fail_at=n;start_attack();assert(!s_is_view_ready&&!pending_task);key(INPUT_BTN_DOWN);key(INPUT_BTN_BACK);dispose();fail_at=0;
 }
 allocations=0;selected();unsigned mode_allocations=allocations;dispose();
 for(unsigned n=1;n<=mode_allocations;++n){allocations=0;fail_at=n;selected();assert(!s_is_view_ready);key(INPUT_BTN_OK);assert(!pending_task);key(INPUT_BTN_BACK);dispose();fail_at=0;}
 puts("PASS: live AP MAC updates after asynchronous startup, read failure/recovery, portal/browser handoff, async placeholder deletion, filters, BACK, selection/reentry, start rejection, real builders/input, template return, submit preview/UTF-8/truncation/scroll, state updates, cancellation, allocation/task failures and reentry");
}
"""

includes = [WORK, BASE, UI / "include", UI / "screens/wifi/include",
            ROOT / "firmware_p4/components/Applications/wifi/include",
            ROOT / "firmware_p4/components/Service/wifi/include"]
includes += [UI / "components" / name / "include" for name in (
    "menu_component", "toggle", "intensity_bar", "button", "file_icon", "chrome",
)]
includes += [ROOT / "firmware_p4/managed_components/lvgl__lvgl",
             ROOT / "firmware_p4/managed_components/lvgl__lvgl/src"]
for name, assertions in (("wifi_hotspot_ui", HOTSPOT), ("wifi_evil_twin_ui", PORTAL)):
    source = WORK / (name + "_test.c")
    source.write_text(NOTICE + COMMON + f'\n#include "{UI / "screens/wifi" / (name + ".c")}"\n'
                      + HELPERS + assertions)
    binary = WORK / name
    command = [os.environ.get("HIGHBOY_HOST_CC", "/usr/bin/cc"), "-std=gnu11", "-g",
               "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
               "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE",
               *["-I" + str(path) for path in includes], str(source),
               str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(binary)]
    subprocess.run(command, check=True, timeout=60)
    subprocess.run([str(binary)], cwd=WORK, check=True, timeout=30)
for path in WORK.glob("*.ppm"):
    path.with_suffix(".ppm.license").write_text(NOTICE)
    Image.open(path).save(path.with_suffix(".png"))
    path.with_suffix(".png.license").write_text(NOTICE)
print("Real LVGL hotspot/portal renders:", WORK)
