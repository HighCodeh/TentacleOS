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

"""Render the production Wi-Fi browser and exercise selection, pause, filters and lifecycle."""
from pathlib import Path
import subprocess
import re
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
WIFI=ROOT/'firmware_p4/components/Applications/wifi'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'wifi-live'
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/'screens/wifi/wifi_live_scan_ui.c').read_text().split('#include',1)[0]
assert re.search(r'case SCREEN_WIFI_TARGET_CLIENTS:\s*return wifi_live_scan_ui_close;', (UI/'ui_manager.c').read_text())
for name in ('ui_chrome.h','ui_metrics.h','ui_theme.h','ui_feedback.h','input_manager.h','ui_manager.h','esp_timer.h','ui_scroll.h','led_control.h','msgbox_ui.h'):
    (WORK/name).write_text(NOTICE+'#pragma once\n')
(WORK/'esp_attr.h').write_text(NOTICE+'#define EXT_RAM_BSS_ATTR\n')
(WORK/'esp_log.h').write_text(NOTICE+'#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n')
(WORK/'esp_err.h').write_text(NOTICE+"""#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FOUND 0x105
""")
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "wifi_live_scan.h"
#include "wifi_ap_inspect.h"
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE,INPUT_ACTION_LONG_PRESS};
enum {INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT,INPUT_BTN_OK};
typedef struct {int button,action;} input_event_t;
static struct {lv_color_t icon_info,icon_coverflow,screen_base,bg_primary,bg_secondary,text_main,text_secondary,border_accent,border_selected,border_inactive,bg_item_top,bg_item_bot;} current_theme;
static void ui_scroll_vertical(lv_obj_t *obj){lv_obj_add_flag(obj,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(obj,LV_DIR_VER);}
static int ui_screen_w(void){return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void){return lv_display_get_vertical_resolution(NULL);}
static void ui_feedback(int event){(void)event;}
'''
def function(source, signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
# Render the same header widgets/assets with explicit, simulated status readings.
header = (UI / "components/header/header_ui.c").read_text()
code += "\n#define LCD_V_RES 320\n"
code += "\n".join(line for line in header.splitlines() if line.startswith(
    ("#define HEADER_HEIGHT", "#define HEADER_ACTIVE_TINT_HEX", "#define BATTERY_"))) + "\n"
code += r'''
static lv_font_t *inter_font;
static lv_image_dsc_t *wifi_dscs[4], *battery_dscs[BATTERY_FRAME_COUNT];
static const char *wifi_paths[]={"wifi_icon_0","wifi_icon_1","wifi_icon_2","wifi_icon_3"};
static const char *battery_paths[]={"battery_1","battery_2","battery_3","battery_4"};
static bool s_sd_mounted=true;
static struct {bool enabled;} g_config_wifi={true},g_config_ble={true};
static bool bluetooth_service_is_running_cached(void){return false;}
static bool bluetooth_visible(void){return false;}
static bool wifi_service_is_active(void){return true;}
static bool wifi_service_is_connected(void){return true;}
typedef struct {bool valid,present,charging,vbus_present,is_soc_estimated;int soc;} battery_snapshot_t;
static bool battery_service_get(battery_snapshot_t *out){*out=(battery_snapshot_t){.valid=true,.present=true,.soc=76};return true;}
static battery_snapshot_t battery_display_snapshot(void){battery_snapshot_t out; battery_service_get(&out); return out;}
static bool sys_time_format_local(char *out,size_t n,const char *fmt){(void)fmt;snprintf(out,n,"12:30");return true;}
static void *font_open(lv_fs_drv_t *drv,const char *path,lv_fs_mode_t mode){(void)drv;(void)mode;return fopen(path,"rb");}
static lv_fs_res_t font_close(lv_fs_drv_t *drv,void *file){(void)drv;return fclose(file)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_read(lv_fs_drv_t *drv,void *file,void *buffer,uint32_t count,uint32_t *read){(void)drv;*read=fread(buffer,1,count,file);return ferror(file)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;}
static lv_fs_res_t font_seek(lv_fs_drv_t *drv,void *file,uint32_t position,lv_fs_whence_t origin){(void)drv;return fseek(file,position,origin==LV_FS_SEEK_SET?SEEK_SET:origin==LV_FS_SEEK_CUR?SEEK_CUR:SEEK_END)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_tell(lv_fs_drv_t *drv,void *file,uint32_t *position){(void)drv;long n=ftell(file);if(n<0)return LV_FS_RES_UNKNOWN;*position=n;return LV_FS_RES_OK;}
static void font_fs_init(void){static lv_fs_drv_t drv;lv_fs_drv_init(&drv);drv.letter='A';drv.open_cb=font_open;drv.close_cb=font_close;drv.read_cb=font_read;drv.seek_cb=font_seek;drv.tell_cb=font_tell;lv_fs_drv_register(&drv);}
'''
from PIL import Image
import json
asset_names = [f"wifi_icon_{i}" for i in range(4)] + [f"battery_{i}" for i in range(1, 5)]
for i, name in enumerate(asset_names):
    asset = Image.open(ROOT / "firmware_p4/assets/icons" / (name + ".png")).convert("RGBA")
    pixels = asset.tobytes("raw", "BGRA")
    code += f"static const uint8_t header_pixels_{i}[]={{" + ",".join(map(str, pixels)) + "};\n"
    code += f"static lv_image_dsc_t header_asset_{i}={{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w={asset.width},.h={asset.height},.stride={asset.width * 4}}},.data_size={len(pixels)},.data=header_pixels_{i}}};\n"
code += "static lv_image_dsc_t *assets_get(const char *path){\n"
for i, name in enumerate(asset_names):
    code += f'if(strstr(path,"{name}"))return &header_asset_{i};\n'
code += "return NULL;}\n"
for signature in ("static void apply_active_tint(", "static void header_set_clock_label(",
                  "static int battery_level_frame(", "static void battery_charge_anim_cb(",
                  "static void battery_render(", "static lv_obj_t *battery_cluster_create(",
                  "void header_ui_attach_status_snapshot(", "void header_ui_create_snapshot("):
    part = function(header, signature)
    part = part.replace('"A:assets/fonts/Inter.bin"', json.dumps("A:" + str(ROOT / "firmware_p4/assets/fonts/Inter.bin")))
    code += part
code += "static bool s_status_enabled=true;\nstatic void header_ui_create(lv_obj_t *root){header_ui_create_snapshot(root); }\n"
code += "static void ui_chrome_compose_title(char *out,size_t n,const char *title){snprintf(out,n,\"%s\",title); }\n"
chrome = (UI / "components/chrome/ui_chrome.c").read_text()
code += '\n#include "esp_log.h"\n'
for signature in ("lv_obj_t *ui_chrome_light_title(", "static lv_obj_t *make_header_container(", "lv_obj_t *ui_chrome_header("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')
code += '\n#include "esp_log.h"\n#include "src/misc/cache/instance/lv_image_cache.h"\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define heap_caps_calloc(n, size, caps) calloc(n, size)\n'
code += "#define GRADIENT_TILE_W" + (UI / "components/chrome/ui_chrome.c").read_text().split("#define GRADIENT_TILE_W", 1)[1]
code += f'\n#define TAG control_skin_tag\n#include "{UI / "components/button/control_skin_ui.c"}"\n#undef TAG\n'

(WORK/'wifi_service.h').write_text(NOTICE+"""#pragma once
#include <stdint.h>
typedef enum {WIFI_AUTH_OPEN,WIFI_AUTH_WEP,WIFI_AUTH_WPA_PSK,WIFI_AUTH_WPA2_PSK,
WIFI_AUTH_WPA_WPA2_PSK,WIFI_AUTH_WPA2_ENTERPRISE,WIFI_AUTH_WPA3_PSK,WIFI_AUTH_WPA2_WPA3_PSK,
WIFI_AUTH_WPA3_ENT_192,WIFI_AUTH_OWE} wifi_auth_mode_t;
typedef enum {WIFI_CIPHER_TYPE_NONE,WIFI_CIPHER_TYPE_WEP40,WIFI_CIPHER_TYPE_WEP104,WIFI_CIPHER_TYPE_TKIP,WIFI_CIPHER_TYPE_CCMP,WIFI_CIPHER_TYPE_TKIP_CCMP,WIFI_CIPHER_TYPE_GCMP,WIFI_CIPHER_TYPE_GCMP256} wifi_cipher_type_t;
typedef struct {uint8_t ssid[33], bssid[6], primary; int8_t rssi; wifi_auth_mode_t authmode;
wifi_cipher_type_t pairwise_cipher,group_cipher;bool wps,phy_11a,phy_11b,phy_11g,phy_11n,phy_11ac,phy_11ax;struct{char cc[3];}country;} wifi_ap_record_t;
""")
(WORK/'spi_protocol.h').write_text(NOTICE+'#pragma once\n#define SPI_WIFI_SCAN_FIELD_UNKNOWN UINT8_MAX\n#define SPI_WIFI_BAND_DUAL 0\n#define SPI_WIFI_BAND_2G 1\n#define SPI_WIFI_BAND_5G 2\n')
code += function(chrome, 'lv_obj_t *ui_chrome_screen_create(').replace("TAG", '"UI_CHROME"')
code += r'''
static wifi_ap_record_t fixtures[WIFI_LIVE_SCAN_MAX_APS];
static wifi_live_scan_observation_t observations[WIFI_LIVE_SCAN_MAX_APS];
static wifi_live_scan_status_t fixture_status;
static int stops, resumes, dones;
static wifi_ap_inspect_snapshot_t fake_inspect;
static int inspect_stops, inspect_starts;
static esp_err_t inspect_start_error;
esp_err_t wifi_ap_inspect_start(const wifi_ap_record_t *ap){
 ++inspect_starts;assert(!fake_inspect.is_busy);fake_inspect=(wifi_ap_inspect_snapshot_t){.ap=*ap,.is_busy=inspect_start_error==0};return inspect_start_error;
}
esp_err_t wifi_ap_inspect_save(const wifi_ap_record_t *ap,const wifi_live_scan_observation_t *stats){(void)stats;return wifi_ap_inspect_start(ap);}
void wifi_ap_inspect_stop(void){inspect_stops++;}
bool wifi_ap_inspect_is_busy(void){return fake_inspect.is_busy;}
void wifi_ap_inspect_snapshot(wifi_ap_inspect_snapshot_t *out){*out=fake_inspect;}
static bool fail_timer;
static esp_err_t start_error;
static void (*input_cb)(const input_event_t*,void*);
static int64_t esp_timer_get_time(void){return (int64_t)lv_tick_get()*1000;}
static void ui_screen_load(lv_obj_t *root){lv_screen_load(root);}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t*,void*),void *ctx){(void)ctx;input_cb=cb;}
esp_err_t wifi_live_scan_start(uint8_t band){
 (void)band; if(start_error)return start_error;
 fixture_status=(wifi_live_scan_status_t){.is_running=true};return ESP_OK;
}
esp_err_t wifi_live_scan_resume(void){assert(!fixture_status.is_running);resumes++;fixture_status.is_running=true;return ESP_OK;}
void wifi_live_scan_stop(void){stops++;}
void wifi_live_scan_get_status(wifi_live_scan_status_t *out){*out=fixture_status;}
esp_err_t wifi_live_scan_get_entry(uint16_t i,wifi_ap_record_t *ap,wifi_live_scan_observation_t *obs){
 if(i>=fixture_status.count)return ESP_ERR_NOT_FOUND;*ap=fixtures[i];*obs=observations[i];return ESP_OK;
}
static lv_timer_t *test_timer_create(lv_timer_cb_t cb,uint32_t period,void *ctx){
 if(fail_timer)return NULL;return lv_timer_create(cb,period,ctx);
}
#define lv_timer_create test_timer_create
'''
code += f'\n#include "{UI / "screens/wifi/wifi_live_scan_ui.c"}"\n#undef lv_timer_create\n'
code += r'''
#define SCREEN_WIFI_MENU 1
#define SCREEN_WIFI_TARGET_CLIENTS 2
static int current_screen, switched_screen, observer_errors, observer_notices;
static void (*queued_callback)(void *);
static void *queued_context;
static int ui_current_screen(void){return current_screen;}
static void ui_switch_screen(int screen){
 switched_screen=current_screen=screen;wifi_live_scan_ui_close();
 ui_screen_load(ui_chrome_screen_create());
}
static void ui_async_call(void (*callback)(void *),void *context){
 assert(!queued_callback);queued_callback=callback;queued_context=context;
}
static void led_signal_error(void){observer_errors++;}
static void msgbox_open(const char *icon,const char *text,const char *button,void *cb,void *ctx){
 (void)icon;(void)cb;(void)ctx;assert(!strcmp(button,"OK"));assert(strstr(text,"Observer unavailable"));observer_notices++;
}
#define TAG OBSERVER_TAG
'''
code += f'\n#include "{UI / "screens/wifi/wifi_target_clients_ui.c"}"\n#undef TAG\n'
code += r'''
static int connects;
static uint8_t connected_bssid[6];
static void connect_ap(const wifi_ap_record_t *ap,void *ctx){assert(ctx==(void*)2);assert(!fixture_status.is_running);connects++;memcpy(connected_bssid,ap->bssid,6);wifi_live_scan_ui_set_connecting(true);}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b){(void)a;(void)b;lv_display_flush_ready(d);}
static void press(int key){assert(input_cb);input_cb(&(input_event_t){.button=key,.action=INPUT_ACTION_PRESS},NULL);}
static void done(void *ctx){assert(ctx==(void*)1);dones++;ui_screen_load(ui_chrome_screen_create());}
static void within_impl(lv_obj_t *obj,lv_obj_t *parent,int line){
 lv_area_t a,b;lv_obj_get_coords(obj,&a);lv_obj_get_coords(parent,&b);
 if(a.x1<b.x1||a.y1<b.y1||a.x2>b.x2||a.y2>b.y2){fprintf(stderr,"line %d bounds %d,%d..%d,%d parent %d,%d..%d,%d text=%s\n",line,a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2,lv_obj_check_type(obj,&lv_label_class)?lv_label_get_text(obj):"object");abort();}
}
#define within(obj,parent) within_impl(obj,parent,__LINE__)
static void check(void){
 lv_obj_update_layout(s_screen);within(s_summary,s_screen);within(s_state,s_screen);within(s_pause,s_screen);
 if(!s_is_detail&&!s_is_options)for(unsigned i=0;i<s_visible;i++)if(i+s_first<s_count){
  within(s_rows[i],s_list);within(s_names[i],s_rows[i]);within(s_meta[i],s_rows[i]);within(s_rssi[i],s_rows[i]);
  lv_area_t a,b;lv_obj_get_coords(s_names[i],&a);lv_obj_get_coords(s_rssi[i],&b);assert(a.x2<b.x1);
  lv_obj_get_coords(s_meta[i],&b);assert(a.y2<b.y1);
  for(unsigned j=0;j<LIVE_BAR_COUNT;j++)within(s_bars[i][j],s_rows[i]);
 }
 if(s_is_detail||s_ap_view==AP_VIEW_SIGNAL){
  within(s_detail_name,s_detail);within(s_detail_mac,s_detail);within(s_detail_signal,s_detail);
  if(!lv_obj_has_flag(s_detail_stats,LV_OBJ_FLAG_HIDDEN))within(s_detail_stats,s_detail);
  within(s_detail_info,s_radio_card);within(s_detail_seen,s_detail);within(s_detail_signal,s_signal_card);
  within(s_signal_card,s_detail);within(s_radio_card,s_detail);within(s_quality,s_signal_card);
  if(!lv_obj_has_flag(s_history,LV_OBJ_FLAG_HIDDEN)){within(s_history,s_detail);for(unsigned i=0;i<WIFI_LIVE_SCAN_HISTORY_COUNT;i++)if(!lv_obj_has_flag(s_history_bars[i],LV_OBJ_FLAG_HIDDEN))within(s_history_bars[i],s_history);}

 }
 if(s_ap_view==AP_VIEW_ACTIONS){
  within(s_ap_signal_card,s_ap_panel);within(s_ap_radio_card,s_ap_panel);within(s_ap_signal,s_ap_signal_card);
  within(s_ap_quality,s_ap_signal_card);within(s_ap_channel,s_ap_radio_card);within(s_ap_auth,s_ap_radio_card);
 }
 if(s_ap_view==AP_VIEW_ACTIONS||s_ap_view==AP_VIEW_CLIENTS){
  for(unsigned i=0;i<LIVE_MAX_ROWS;i++)if(!lv_obj_has_flag(s_ap_rows[i],LV_OBJ_FLAG_HIDDEN)){
   within(s_ap_rows[i],s_ap_panel);within(s_ap_titles[i],s_ap_rows[i]);
   if(!lv_obj_has_flag(s_ap_captions[i],LV_OBJ_FLAG_HIDDEN))within(s_ap_captions[i],s_ap_rows[i]);
   if(!lv_obj_has_flag(s_ap_icons[i],LV_OBJ_FLAG_HIDDEN))within(s_ap_icons[i],s_ap_rows[i]);
  }
 }
 if(s_ap_view==AP_VIEW_SAVED){within(s_ap_message,s_ap_panel);within(s_ap_hint,s_ap_panel);}
 if(s_is_options)for(unsigned i=0;i<LIVE_OPTION_COUNT;i++){within(s_option_rows[i],s_options);within(s_option_values[i],s_option_rows[i]);}
 for(unsigned i=0;i<3;i++)within(s_actions[i].root,s_screen);
}
static void snapshot(const char *name,unsigned wide,unsigned theme){
 check();lv_refr_now(NULL);lv_draw_buf_t *shot=lv_snapshot_take(s_screen,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[100];snprintf(path,sizeof(path),"%s-%u-%u.ppm",name,wide,theme);FILE *f=fopen(path,"wb");assert(f);
 fprintf(f,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;y++)for(unsigned x=0;x<shot->header.w;x++){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,f)==3);
 }fclose(f);lv_draw_buf_destroy(shot);
}
static void fill(unsigned count){
 fixture_status.count=count;
 for(unsigned i=0;i<count;i++){
  fixtures[i]=(wifi_ap_record_t){.bssid={1,2,3,4,5,i},.primary=i%2?36:6,.rssi=-40-(i%50),.authmode=i%3?WIFI_AUTH_WPA2_PSK:WIFI_AUTH_OPEN};
  snprintf((char*)fixtures[i].ssid,33,"%s",i==0?"High Boy Lab":i==1?"Guest Wi-Fi":i==2?"": "Network with a very long SSID 123");
  observations[i]=(wifi_live_scan_observation_t){.rssi_min=-95,.rssi_max=-35,.samples=26,.rssi_sum=-1560,.last_seen_ms=lv_tick_get(),.history_count=16,.history_head=4};
  for(unsigned n=0;n<16;n++)observations[i].recent_rssi[n]=-90+((n*7)%55);
 }
}
int main(void){
 lv_init();font_fs_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
 for(unsigned wide=0;wide<2;wide++)for(unsigned theme=0;theme<2;theme++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(theme?0xf5f1fa:0x000000);current_theme.bg_primary=current_theme.screen_base;
  current_theme.bg_secondary=lv_color_hex(theme?0xede5f5:0x261e32);current_theme.text_main=lv_color_hex(theme?0x18082e:0xffffff);
  current_theme.text_secondary=lv_color_hex(theme?0x4c385e:0xaaa0ba);current_theme.border_accent=lv_color_hex(theme?0x6a309a:0xb58af5);
  current_theme.border_selected=lv_color_hex(theme?0x007c45:0x00e676);
  current_theme.icon_info=current_theme.text_main;
  current_theme.border_inactive=lv_color_hex(0x333333);current_theme.bg_item_top=lv_color_hex(theme?0xf0e7fa:0x210d3d);
  current_theme.bg_item_bot=lv_color_hex(theme?0xd8c6ef:0x0c0618);
  fixture_status.is_running=false;assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);
  snapshot("empty",wide,theme);fill(8);refresh(NULL);assert(s_count==8);snapshot("list",wide,theme);
  press(INPUT_BTN_DOWN);uint8_t selected=s_identity[5];fixtures[0].rssi=-99;refresh(NULL);assert(s_identity[5]==selected);
  press(INPUT_BTN_OK);assert(s_is_detail&&fixture_status.is_running);snapshot("detail",wide,theme);
  press(INPUT_BTN_BACK);assert(!s_is_detail&&s_identity[5]==selected);
  lv_display_set_resolution(display,wide?240:320,wide?320:240);lv_obj_update_layout(s_screen);check();
  assert(s_identity[5]==selected && fixture_status.is_running);press(INPUT_BTN_OK);check();press(INPUT_BTN_BACK);
  lv_display_set_resolution(display,wide?320:240,wide?240:320);lv_obj_update_layout(s_screen);check();
  press(INPUT_BTN_LEFT);assert(s_is_options);snapshot("filters",wide,theme);press(INPUT_BTN_OK);assert(s_filter==1&&s_count==3);
  press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);assert(s_sort==1);press(INPUT_BTN_BACK);assert(!s_is_options);
  press(INPUT_BTN_RIGHT);assert(s_pause_requested);int before=resumes;press(INPUT_BTN_RIGHT);assert(resumes==before);
  fixture_status.is_running=false;refresh(NULL);assert(!s_pause_requested);snapshot("paused",wide,theme);
  press(INPUT_BTN_RIGHT);assert(fixture_status.is_running&&resumes==before+1&&fixture_status.count==8);
  fixture_status.is_running=false;fixture_status.error=ESP_ERR_TIMEOUT;refresh(NULL);assert(s_count==3);snapshot("error",wide,theme);
  press(INPUT_BTN_LEFT);press(INPUT_BTN_UP);press(INPUT_BTN_LEFT);press(INPUT_BTN_BACK);assert(s_filter==0);
  fill(WIFI_LIVE_SCAN_MAX_APS);fixture_status.is_full=true;refresh(NULL);
  for(unsigned i=0;i<WIFI_LIVE_SCAN_MAX_APS;i++)press(INPUT_BTN_DOWN);assert(s_selected==127);snapshot("last-page",wide,theme);
  fixture_status.is_running=true;int old=dones;press(INPUT_BTN_BACK);assert(dones==old&&s_finish_requested);
  fixture_status.is_running=false;refresh(NULL);assert(dones==old+1&&!s_timer&&!s_screen);
  lv_tick_inc(20);lv_timer_handler();
  // Joining drains the scan and keeps this exact browser and selected AP.
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);fill(8);refresh(NULL);
  wifi_live_scan_ui_set_connect_action(connect_ap,(void*)2);press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);
  lv_obj_t *join_root=s_screen;uint8_t join_mac[6];memcpy(join_mac,s_identity,6);int prior_connects=connects;
  press(INPUT_BTN_OK);assert(s_connect_pending&&connects==prior_connects&&s_screen==join_root);
  press(INPUT_BTN_DOWN);fixture_status.is_running=false;refresh(NULL);
  assert(connects==prior_connects+1&&s_screen==join_root&&s_is_detail&&s_is_connecting);
  assert(!memcmp(join_mac,connected_bssid,6));snapshot("connect",wide,theme);
  wifi_live_scan_ui_set_connecting(false);press(INPUT_BTN_BACK);assert(!s_is_detail&&s_screen==join_root);
  press(INPUT_BTN_OK);fixture_status.is_running=true;press(INPUT_BTN_OK);press(INPUT_BTN_BACK);fixture_status.is_running=false;refresh(NULL);assert(!s_screen&&connects==prior_connects+1);
  lv_tick_inc(20);lv_timer_handler();
  // Programmatic navigation cancels the worker exactly once, no late done callback.
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);lv_obj_t *root=s_screen;before=stops;
  wifi_live_scan_ui_close();wifi_live_scan_ui_close();assert(stops==before+1&&!s_timer);lv_screen_load(ui_chrome_screen_create());lv_obj_delete(root);
  fixture_status.is_running=false;assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);root=s_screen;before=stops;
  lv_screen_load(ui_chrome_screen_create());lv_obj_delete(root);assert(stops==before+1&&!s_timer&&!s_screen);
  fixture_status.is_running=false;fail_timer=true;before=stops;
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_ERR_NO_MEM&&!s_timer&&!s_screen&&stops==before);fail_timer=false;
  start_error=ESP_ERR_INVALID_STATE;
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==start_error&&!s_timer&&!s_screen&&stops==before);start_error=0;
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);wifi_live_scan_ui_set_limit(1000,false);
  lv_tick_inc(1001);refresh(NULL);assert(s_finish_requested);fixture_status.is_running=false;refresh(NULL);assert(!s_screen);
  lv_tick_inc(20);lv_timer_handler();
  // Survey completion keeps the same live browser, with no legacy results callback.
  assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK);wifi_live_scan_ui_keep_results(true);
  wifi_live_scan_ui_set_limit(1000,false);fill(8);refresh(NULL);old=dones;
  lv_tick_inc(1001);refresh(NULL);assert(s_completed&&!s_finish_requested&&dones==old);
  fixture_status.is_running=false;refresh(NULL);assert(s_screen&&s_count==8&&dones==old);
  snapshot("complete",wide,theme);
  uint8_t identity[6];memcpy(identity,s_identity,6);
  press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_ACTIONS);snapshot("ap-actions",wide,theme);
  press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_SIGNAL&&fake_inspect.is_busy);snapshot("ap-waiting",wide,theme);
  fixtures[s_order[s_selected]].rssi=-99;refresh(NULL);assert(memcmp(identity,s_target.bssid,6)==0);
  fake_inspect.is_monitoring=true;fake_inspect.has_signal=true;fake_inspect.ap.rssi=-52;fake_inspect.signal=observations[0];
  refresh(NULL);snapshot("ap-signal",wide,theme);
  int stopped=inspect_stops;press(INPUT_BTN_BACK);assert(s_ap_view==AP_VIEW_ACTIONS&&inspect_stops==stopped+1);
  press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_ACTIONS); // stop must finish before another radio action
  fake_inspect.is_busy=false;press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_CLIENTS);snapshot("ap-clients-empty",wide,theme);
  fake_inspect.is_monitoring=true;fake_inspect.client_count=12;
  for(int i=0;i<12;i++){fake_inspect.clients[i]=(wifi_ap_inspect_client_t){.mac={2,4,6,8,10,i},.frames=123,.rssi=-65,.has_rssi=i!=0};}
  refresh(NULL);snapshot("ap-clients",wide,theme);
  for(int i=0;i<12;i++)press(INPUT_BTN_DOWN);assert(s_client_first==12-s_visible);check();
  press(INPUT_BTN_OK);assert(s_inspect_paused);fake_inspect.is_busy=false;press(INPUT_BTN_OK);assert(!s_inspect_paused&&fake_inspect.is_busy);
  press(INPUT_BTN_BACK);fake_inspect.is_busy=false;press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_SAVED);
  fake_inspect.is_busy=false;fake_inspect.error=ESP_ERR_INVALID_STATE;refresh(NULL);snapshot("ap-save-failed",wide,theme);
  press(INPUT_BTN_OK);assert(fake_inspect.is_busy);fake_inspect.is_saved=true;fake_inspect.is_busy=false;
  snprintf(fake_inspect.path,sizeof(fake_inspect.path),"/sdcard/tentacle/wifi/loot/networks/ap_020406080A00_123456.json");
  refresh(NULL);snapshot("ap-saved",wide,theme);press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_ACTIONS);
  press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);assert(s_ap_view==AP_VIEW_DETAILS);snapshot("ap-profile",wide,theme);
  assert(strstr(lv_label_get_text(s_profile_text),"WPS:"));press(INPUT_BTN_DOWN);press(INPUT_BTN_BACK);assert(s_ap_view==AP_VIEW_ACTIONS);
  press(INPUT_BTN_BACK);assert(s_ap_view==AP_VIEW_NONE&&!s_is_detail);
  assert(!s_is_detail&&memcmp(identity,s_identity,6)==0);
  press(INPUT_BTN_RIGHT);assert(fixture_status.is_running&&!s_completed&&s_count==8);
  press(INPUT_BTN_BACK);fixture_status.is_running=false;refresh(NULL);assert(!s_screen&&dones==old+1);
  lv_tick_inc(20);lv_timer_handler();
 }

 // Target Observer uses the actual entrypoint and the same live browser on return.
 for(int wide=0;wide<2;wide++)for(int light=0;light<2;light++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(light?0xffffff:0x101010);
  current_theme.bg_primary=current_theme.screen_base;
  current_theme.bg_secondary=lv_color_hex(light?0xf2f2f2:0x181818);
  current_theme.text_main=lv_color_hex(light?0x101010:0xffffff);
  current_theme.text_secondary=lv_color_hex(light?0x404040:0xcccccc);
  current_theme.bg_item_top=current_theme.bg_secondary;current_theme.bg_item_bot=current_theme.bg_secondary;
  fake_inspect=(wifi_ap_inspect_snapshot_t){0};fixture_status.is_running=false;
  current_screen=SCREEN_WIFI_TARGET_CLIENTS;ui_wifi_target_clients_open();
  assert(s_is_clients_browser&&s_keep_results&&s_screen&&!queued_callback);fill(8);refresh(NULL);
  lv_obj_t *observer_root=s_screen;wifi_live_scan_ui_set_filter(2);press(INPUT_BTN_DOWN);
  uint8_t chosen[6];memcpy(chosen,s_identity,6);unsigned chosen_filter=s_filter;
  snapshot("observer-network-list",wide,light);
  int before=inspect_starts;press(INPUT_BTN_OK);
  assert(inspect_starts==before+1&&s_ap_view==AP_VIEW_CLIENTS&&s_screen==observer_root);
  assert(!memcmp(chosen,s_target.bssid,6));
  fixture_status.is_running=false;fake_inspect.is_monitoring=true;
  fake_inspect.client_count=1;fake_inspect.clients[0]=(wifi_ap_inspect_client_t){.mac={2,3,4,5,6,7},.frames=12};
  refresh(NULL);assert(strstr(lv_label_get_text(s_ap_captions[0]),"RSSI --"));
  snapshot("observer-clients",wide,light);
  press(INPUT_BTN_BACK);assert(s_ap_view==AP_VIEW_NONE&&s_screen==observer_root&&s_filter==chosen_filter);
  assert(!memcmp(chosen,s_identity,6));assert(strstr(lv_label_get_text(s_state),"Stopping observer"));
  press(INPUT_BTN_OK);assert(inspect_starts==before+1&&s_ap_view==AP_VIEW_NONE);
  fake_inspect.is_busy=false;inspect_start_error=ESP_ERR_TIMEOUT;press(INPUT_BTN_OK);
  assert(s_ap_view==AP_VIEW_CLIENTS&&inspect_starts==before+2);
  assert(!strcmp(lv_label_get_text(s_ap_message),"Observer unavailable"));
  assert(strstr(lv_label_get_text(s_ap_hint),"BACK to networks"));snapshot("observer-error",wide,light);
  inspect_start_error=0;press(INPUT_BTN_OK);assert(fake_inspect.is_busy&&inspect_starts==before+3);
  press(INPUT_BTN_BACK);fake_inspect.is_busy=false;refresh(NULL);
  assert(s_screen==observer_root&&!memcmp(chosen,s_identity,6));
  lv_obj_send_event(s_rows[s_selected-s_first],LV_EVENT_CLICKED,NULL);
  assert(s_ap_view==AP_VIEW_CLIENTS&&inspect_starts==before+4);
  press(INPUT_BTN_BACK);fake_inspect.is_busy=false;refresh(NULL);
  press(INPUT_BTN_BACK);refresh(NULL);assert(switched_screen==SCREEN_WIFI_MENU&&!s_screen&&!s_timer);
  lv_tick_inc(20);lv_timer_handler();
 }
 // Failure callbacks cannot replace a later screen or report success.
 current_screen=SCREEN_WIFI_TARGET_CLIENTS;start_error=ESP_ERR_INVALID_STATE;
 int notices_before=observer_notices,errors_before=observer_errors;ui_wifi_target_clients_open();
 assert(!s_screen&&queued_callback&&observer_errors==errors_before+1);
 void (*callback)(void*)=queued_callback;void *context=queued_context;queued_callback=NULL;
 callback(context);assert(observer_notices==notices_before+1&&switched_screen==SCREEN_WIFI_MENU);
 current_screen=SCREEN_WIFI_TARGET_CLIENTS;ui_wifi_target_clients_open();assert(queued_callback);
 callback=queued_callback;context=queued_context;queued_callback=NULL;current_screen=SCREEN_WIFI_MENU;
 callback(context);assert(observer_notices==notices_before+1);start_error=0;
 current_screen=SCREEN_WIFI_TARGET_CLIENTS;start_error=ESP_ERR_INVALID_STATE;ui_wifi_target_clients_open();
 callback=queued_callback;context=queued_context;queued_callback=NULL;start_error=0;
 fixture_status.is_running=false;ui_wifi_target_clients_open();
 lv_obj_t *replacement=s_screen;callback(context);assert(s_screen==replacement&&observer_notices==notices_before+1);
 scan_closed((void *)(uintptr_t)(s_open_generation-1));assert(s_screen==replacement);
 fill(2);refresh(NULL);press(INPUT_BTN_OK);int stop_before=inspect_stops;
 lv_obj_t *observer_root=s_screen;wifi_live_scan_ui_close();wifi_live_scan_ui_close();
 assert(inspect_stops==stop_before+1&&!s_timer&&!s_screen);
 lv_screen_load(ui_chrome_screen_create());lv_obj_delete(observer_root);
 assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_ERR_INVALID_STATE);
 fake_inspect.is_busy=false;fixture_status.is_running=false;
 assert(wifi_live_scan_ui_open(0,done,(void*)1)==ESP_OK&&!s_is_clients_browser);
 press(INPUT_BTN_BACK);fixture_status.is_running=false;refresh(NULL);lv_tick_inc(20);lv_timer_handler();
 puts("PASS: Target Observer direct selection, retained BACK/filter/BSSID, stop drain, startup errors/retry/stale callback, Wi-Fi live list, stable BSSID, 128 APs, filters/sort, pause/resume, errors, lifecycle, allocation failures, timer and portrait/landscape/light/dark bounds");
}
'''
source=WORK/'test.c';source.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE']
for folder in (WORK,BASE,UI/'components/button/include',UI/'screens/wifi/include',UI/'include',WIFI/'include',ROOT/'firmware_p4/components/Service/wifi/include',ROOT/'firmware_p4/managed_components/lvgl__lvgl'):
    command+=['-I'+str(folder)]
command += [str(source),str(UI/'components/button/control_glyphs.c'),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],cwd=WORK,check=True,timeout=60)
for ppm in WORK.glob('*.ppm'):
    Image.open(ppm).save(ppm.with_suffix('.png'))
    ppm.with_suffix('.png.license').write_text(NOTICE)
    ppm.with_suffix('.ppm.license').write_text(NOTICE)
