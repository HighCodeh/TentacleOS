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

"""Real LVGL Read session: list, details, saves, errors and retained selection."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
APPS = ROOT / "firmware_p4/components/Applications/SubGhz"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "subghz-receive"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/subghz/subghz_receive_ui.c").read_text().split("#include", 1)[0]
for name in ("ui_chrome.h", "ui_metrics.h", "ui_feedback.h", "ui_manager.h", "ui_theme.h",
             "led_control.h", "notify_ui.h", "input_manager.h", "keyboard_ui.h"):
    (WORK / name).write_text(NOTICE + "#pragma once\n")
(WORK / "esp_err.h").write_text(NOTICE + """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NOT_SUPPORTED 0x106
static const char *esp_err_to_name(int error) { (void)error; return "failure"; }
""")
(WORK / "esp_log.h").write_text(NOTICE + "#define ESP_LOGE(tag, ...) ((void)(tag))\n#define ESP_LOGI(tag, ...) ((void)(tag))\n")
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "subghz_receiver.h"
#include "subghz_settings.h"
#define SCREEN_SUBGHZ_MENU 1
#define SCREEN_SUBGHZ_SEND 2
#define UI_FB_NAV 1
#define UI_FB_READ 2
#define UI_FB_WRITE 3
#define NOTIFY_WARNING 1
#define NOTIFY_SAVED 2
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
enum { INPUT_ACTION_PRESS, INPUT_ACTION_REPEAT, INPUT_ACTION_RELEASE, INPUT_ACTION_LONG_PRESS };
enum { INPUT_BTN_BACK, INPUT_BTN_UP, INPUT_BTN_DOWN, INPUT_BTN_LEFT, INPUT_BTN_RIGHT, INPUT_BTN_OK };
typedef struct { int action, button; } input_event_t;
static struct { lv_color_t icon_info,icon_coverflow,screen_base,bg_primary,bg_secondary,text_main,text_secondary,border_accent,border_selected,border_inactive,bg_item_top,bg_item_bot; } current_theme;
static bool running, fail_start, fail_save, is_gone, delayed_stop, save_ready;
static uint32_t saving_seq;
static char saving_name[40];
static unsigned starts, stops, discarded, saved, opened_keyboard, next_screen;
static void (*submit_cb)(const char *,void *);
static subghz_rx_history_entry_t entries[SUBGHZ_RX_HISTORY_CAPACITY];
static subghz_rx_history_status_t history;
static int ui_screen_w(void) { return lv_display_get_horizontal_resolution(NULL); }
static int ui_screen_h(void) { return lv_display_get_vertical_resolution(NULL); }
static void ui_feedback(int event) { (void)event; }
static void led_signal_error(void) {}
static void led_signal_info(void) {}
static void notify(int type,const char *text) { (void)type; assert(text[0]); }
static lv_obj_t *ui_chrome_screen_create(void) {
 lv_obj_t *screen=lv_obj_create(NULL);lv_obj_set_style_pad_all(screen,0,0);
 lv_obj_set_style_border_width(screen,0,0);lv_obj_remove_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
 lv_obj_set_style_bg_color(screen,current_theme.screen_base,0);return screen;
}
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx) { assert(cb && !ctx); }
static void clear_slot(lv_event_t *e) { lv_obj_t **slot=lv_event_get_user_data(e);if(*slot==lv_event_get_target(e))*slot=NULL; }
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root) { *slot=root;lv_obj_add_event_cb(root,clear_slot,LV_EVENT_DELETE,slot);lv_screen_load(root); }
static void ui_switch_screen(int screen) { next_screen=screen; }
static void keyboard_open_filename(const char *prompt,const char *name,uint32_t max,void (*cb)(const char *,void *)) {
 assert(prompt[0]&&name[0]&&max==39);submit_cb=cb;++opened_keyboard;
}
subghz_settings_t subghz_settings_get(void) {
 subghz_settings_t config={.freq=315000000};
 assert(cc1101_config_from_preset(CC1101_PRESET_OOK_270KHZ,&config.radio)==ESP_OK);return config;
}
esp_err_t subghz_receiver_start_configured(subghz_mode_t mode,const cc1101_radio_config_t *config,uint32_t freq) {
 assert(mode==SUBGHZ_MODE_READ&&freq==315000000&&!running);++starts;running=!fail_start;return fail_start?ESP_FAIL:ESP_OK;
}
void subghz_receiver_stop(void) { ++stops;if(!delayed_stop)running=false; }
void subghz_receiver_discard(void) { ++discarded;history=(subghz_rx_history_status_t){0}; }
bool subghz_receiver_is_running(void) { return running; }
esp_err_t subghz_receiver_get_error(void) { return ESP_OK; }
bool subghz_receiver_get_progress(subghz_rx_progress_t *out) { *out=(subghz_rx_progress_t){.frequency_hz=315000000};return true; }
bool subghz_receiver_history_status(subghz_rx_history_status_t *out) { *out=history;return true; }
bool subghz_receiver_history_get(uint32_t i,subghz_rx_history_entry_t *out) {
 if(i>=history.count)return false;*out=entries[i];out->result.data.protocol_name=out->result.name_buf;return true;
}
esp_err_t subghz_receiver_save(uint32_t seq,const char *name) {
 assert(!running);if(fail_save)return ESP_ERR_INVALID_STATE;
 for(unsigned i=0;i<history.count;i++)if(entries[i].result.seq==seq){entries[i].is_saved=true;
 snprintf(entries[i].result.save_name,40,"%s",name);++history.revision;++saved;return ESP_OK;}return ESP_FAIL;
}
esp_err_t subghz_receiver_save_async(uint32_t seq,const char *name) {
 if(is_gone)return ESP_ERR_NOT_FOUND;
 saving_seq=seq;snprintf(saving_name,40,"%s",name);save_ready=false;return ESP_OK;
}
bool subghz_receiver_save_complete(uint32_t seq,esp_err_t *out) {
 if(!save_ready||seq!=saving_seq)return false;*out=subghz_receiver_save(seq,saving_name);return true;
}
void ui_subghz_send_return_to_continuous(void) {}
esp_err_t ui_subghz_send_capture(uint32_t seq) { assert(!running&&seq);return ESP_OK; }
'''

def function(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    end, depth = brace + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"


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
code += "static bool s_status_enabled=false;\nstatic void header_ui_create(lv_obj_t *root){header_ui_create_snapshot(root); }\n"
code += "static void ui_chrome_compose_title(char *out,size_t n,const char *title){snprintf(out,n,\"%s\",title); }\n"
chrome = (UI / "components/chrome/ui_chrome.c").read_text()
code += '\n#include "esp_log.h"\n'
for signature in ("lv_obj_t *ui_chrome_light_title(", "static lv_obj_t *make_header_container(", "lv_obj_t *ui_chrome_header("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')
code += '\n#include "esp_log.h"\n#include "src/misc/cache/instance/lv_image_cache.h"\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define heap_caps_calloc(n, size, caps) calloc(n, size)\n'
code += "#define GRADIENT_TILE_W" + (UI / "components/chrome/ui_chrome.c").read_text().split("#define GRADIENT_TILE_W", 1)[1]
code += f'\n#define TAG control_skin_tag\n#include "{UI / "components/button/control_skin_ui.c"}"\n#undef TAG\n'
code += f'\n#include "{UI / "components/scroll/ui_scroll.c"}"\n'
asset = ROOT / "firmware_p4/assets/animations/subghz_listening.gif"
section = ".section __TEXT,__const" if sys.platform == "darwin" else ".section .rodata"
embedded = WORK / "listening.S"
embedded.write_text(NOTICE + section + "\n.globl _binary_subghz_listening_gif_start\n"
                    "_binary_subghz_listening_gif_start:\n.incbin " + json.dumps(str(asset)) +
                    "\n.globl _binary_subghz_listening_gif_end\n_binary_subghz_listening_gif_end:\n")
code += f'\n#include "{UI / "screens/subghz/subghz_receive_ui.c"}"\n'
code += r'''
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *buffer) { lv_display_flush_ready(display); }
static void press(int button) { input(&(input_event_t){.button=button,.action=INPUT_ACTION_PRESS},NULL); }
static void bounds(lv_obj_t *obj) {
 lv_area_t a;lv_obj_get_coords(obj,&a);assert(a.x1>=0&&a.x2<ui_screen_w());
 assert(a.y1>=UI_CHROME_HEADER_H&&a.y2<ui_screen_h()-KEYBAR_HEIGHT);
}
static void check(void) {
 lv_obj_update_layout(s_screen);bounds(s_status);
 if(s_view==RECEIVE_LIST){bounds(s_list);bounds(s_frequency);if(s_row_count)bounds(s_rows[s_selected]);}
 if(s_view==RECEIVE_DETAIL||s_view==RECEIVE_INFO)bounds(s_detail);
 for(unsigned i=0;i<KEYBAR_SLOTS;i++) {
  lv_area_t cap,name;lv_obj_get_coords(s_keycaps[i],&cap);lv_obj_get_coords(s_keynames[i],&name);
  assert(cap.x1>=0&&name.x2<ui_screen_w()&&cap.x2<name.x1);
  assert(cap.y1>=ui_screen_h()-KEYBAR_HEIGHT&&cap.y2<ui_screen_h());
  assert(name.y1>=ui_screen_h()-KEYBAR_HEIGHT&&name.y2<ui_screen_h());
 }
 if(s_view==RECEIVE_LIST&&s_row_count) {
  lv_area_t row;lv_obj_get_coords(s_rows[s_selected],&row);
  lv_obj_t *labels[]={s_names[s_selected],s_keys[s_selected],s_badges[s_selected]};
  for(unsigned i=0;i<3;i++) {lv_area_t a;lv_obj_get_coords(labels[i],&a);
   if (!(a.x1>=row.x1&&a.x2<=row.x2&&a.y1>=row.y1&&a.y2<=row.y2))
    fprintf(stderr,"Row %u label %u: (%d,%d)-(%d,%d), row (%d,%d)-(%d,%d)\n",
     s_selected,i,a.x1,a.y1,a.x2,a.y2,row.x1,row.y1,row.x2,row.y2);
   assert(a.x1>=row.x1&&a.x2<=row.x2&&a.y1>=row.y1&&a.y2<=row.y2);
  }
 }
}
static void snapshot(const char *name,unsigned wide,unsigned theme) {
 lv_obj_update_layout(s_screen);lv_refr_now(NULL);lv_draw_buf_t *shot=lv_snapshot_take(s_screen,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[100];snprintf(path,sizeof(path),"%s-%u-%u.ppm",name,wide,theme);FILE *f=fopen(path,"wb");assert(f);
 fprintf(f,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;y++)for(unsigned x=0;x<shot->header.w;x++){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,f)==3);
 }fclose(f);lv_draw_buf_destroy(shot);
}
int main(void) {
 lv_init();font_fs_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(display,flush);lv_obj_t *blank=lv_screen_active();
 for(unsigned wide=0;wide<2;wide++)for(unsigned theme=0;theme<2;theme++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_black();current_theme.bg_primary=lv_color_black();
  current_theme.bg_secondary=lv_color_hex(theme?0xede5f5:0x261e32);
  current_theme.text_main=lv_color_white();
  current_theme.text_secondary=lv_color_hex(0xa0a0a0);
  current_theme.border_accent=lv_color_hex(theme?0x00d9ff:0x834ec6);
  current_theme.border_selected=lv_color_hex(theme?0x4de5ff:0x00e676);
  current_theme.icon_info=current_theme.text_main;
  current_theme.border_inactive=lv_color_hex(0x333333);
  current_theme.bg_item_top=lv_color_hex(theme?0x050f14:0x000000);
  current_theme.bg_item_bot=lv_color_hex(theme?0x0d2633:0x2e0157);
  ui_subghz_receive_open();assert(running&&s_view==RECEIVE_LIST);check();
  assert(s_listening != NULL && lv_gif_is_loaded(s_listening));
  assert(!s_animation_paused && lv_obj_has_flag(s_footer, LV_OBJ_FLAG_HIDDEN));
  assert(lv_obj_get_width(s_empty)==ui_screen_w() && lv_obj_get_height(s_empty)==ui_screen_h());
  lv_tick_inc(50);lv_timer_handler();
  const lv_image_dsc_t *frame=lv_image_get_src(s_listening);
  for(unsigned y=0;y<75;y++)for(unsigned x=0;x<240;x++)assert(frame->data[y*frame->header.stride+x*4+3]==0);
  snapshot("listening",wide,theme);
  for(unsigned frame=0;frame<40;frame++){lv_tick_inc(50);lv_timer_handler();}
  assert(s_listening != NULL && lv_gif_is_loaded(s_listening));
  snapshot("listening-loop",wide,theme);
  press(INPUT_BTN_LEFT);assert(s_animation_paused&&!running);tick(NULL);
  snapshot("listening-paused",wide,theme);
  press(INPUT_BTN_LEFT);assert(!s_animation_paused&&running);
  for(unsigned i=0;i<8;i++){
   entries[i]=(subghz_rx_history_entry_t){.receptions=i+1,.result={.seq=i+1,.decoded=true,.freq=315000000,
    .pulse_count=144,.frame_count=3,.matching_frames=3,.has_rssi=true,.rssi_dbm=-62,.elapsed_ms=640}};
   strcpy(entries[i].result.name_buf,i==7?"KeeLoq long protocol name test1":"Princeton");strcpy(entries[i].result.save_name,"Signal");
   entries[i].result.data=(subghz_data_t){.raw_value=0xA1B200+i,.bit_count=24,.btn=i};
   entries[i].result.radio=subghz_settings_get().radio;
  }
  strcpy(entries[0].result.name_buf,"FramingOnly");
  entries[0].result.data=(subghz_data_t){.bit_count=56,.is_format_only=true};
  strcpy(entries[0].result.data.protocol_fields,"Protocol: FramingOnly\nBit: 56\nCapture: Format only\n");
  strcpy(entries[6].result.name_buf,"Hormann BiSecur");
  entries[6].result.data.bit_count=176;
  strcpy(entries[6].result.data.key_text,"01 23 45 67 89 AB CD EF 01 23 45 67 89 AB CD EF 01 23 45 67 89 AB");
  strcpy(entries[6].result.data.protocol_fields,"Protocol: Hormann BiSecur\nBit: 176\nKey: 01 23 45 67 89 AB CD EF 01 23 45 67 89 AB CD EF 01 23 45 67 89 AB\n");
  history.count=8;history.revision++;tick(NULL);check();assert(s_listening==NULL && s_empty==NULL);
  assert(!lv_obj_has_flag(s_footer, LV_OBJ_FLAG_HIDDEN));snapshot("list",wide,theme);
  assert(!strcmp(lv_label_get_text(s_keys[0]),"Format only"));
  press(INPUT_BTN_OK);tick(NULL);assert(s_view==RECEIVE_DETAIL);check();snapshot("format",wide,theme);
  press(INPUT_BTN_LEFT);assert(s_view==RECEIVE_DETAIL&&!s_keep_history);
  press(INPUT_BTN_RIGHT);assert(s_view==RECEIVE_INFO);check();snapshot("format-info",wide,theme);
  press(INPUT_BTN_BACK);press(INPUT_BTN_BACK);assert(s_view==RECEIVE_LIST&&s_selected==0);
  for(unsigned i=0;i<6;i++)press(INPUT_BTN_DOWN);check();assert(s_selected==6);
  history.revision++;entries[0].receptions++;tick(NULL);assert(s_selected==6);check();
  delayed_stop=true;press(INPUT_BTN_OK);assert(s_wants_detail&&s_view==RECEIVE_LIST);tick(NULL);assert(s_view==RECEIVE_LIST);
  running=false;delayed_stop=false;tick(NULL);assert(s_view==RECEIVE_DETAIL&&s_selected_entry.result.seq==7);check();snapshot("detail",wide,theme);
  press(INPUT_BTN_RIGHT);assert(s_view==RECEIVE_INFO&&!running);check();snapshot("info",wide,theme);
  press(INPUT_BTN_BACK);assert(s_view==RECEIVE_DETAIL&&!running);check();
  press(INPUT_BTN_OK);assert(submit_cb&&opened_keyboard);
  fail_save=true;unsigned before=saved;submit_cb("used_name",NULL);assert(s_is_saving);press(INPUT_BTN_BACK);assert(s_view==RECEIVE_DETAIL);tick(NULL);assert(saved==before);save_ready=true;tick(NULL);assert(saved==before&&!s_selected_entry.is_saved);
  fail_save=false;unsigned keyboards=opened_keyboard;is_gone=true;submit_cb("late",NULL);assert(!s_is_saving&&opened_keyboard==keyboards&&saved==before);is_gone=false;
  submit_cb("my_remote",NULL);save_ready=true;tick(NULL);assert(saved==before+1&&s_selected_entry.is_saved);check();
  press(INPUT_BTN_LEFT);assert(next_screen==SCREEN_SUBGHZ_SEND&&s_keep_history);
  ui_subghz_receive_stop();assert(history.count==8&&!running);
  ui_subghz_receive_open();assert(s_view==RECEIVE_LIST&&running&&s_selected==6&&history.count==8);check();
  press(INPUT_BTN_LEFT);assert(!running&&s_is_paused);press(INPUT_BTN_LEFT);assert(running&&!s_is_paused);
  press(INPUT_BTN_BACK);assert(s_view==RECEIVE_EXIT&&!running);check();press(INPUT_BTN_BACK);assert(s_view==RECEIVE_LIST&&running);
  for(unsigned i=8;i<SUBGHZ_RX_HISTORY_CAPACITY;i++) {entries[i]=entries[0];entries[i].result.seq=i+1;}
  entries[SUBGHZ_RX_HISTORY_CAPACITY-1].result.decoded=false;
  entries[SUBGHZ_RX_HISTORY_CAPACITY-1].result.has_rssi=false;
  entries[SUBGHZ_RX_HISTORY_CAPACITY-1].result.is_limited=true;
  history.count=SUBGHZ_RX_HISTORY_CAPACITY;history.is_full=true;history.revision++;running=false;tick(NULL);unsigned started=starts;
  for(unsigned i=0;i<SUBGHZ_RX_HISTORY_CAPACITY;i++)press(INPUT_BTN_DOWN);check();assert(s_selected==SUBGHZ_RX_HISTORY_CAPACITY-1);
  press(INPUT_BTN_LEFT);assert(starts==started&&s_is_paused);press(INPUT_BTN_OK);assert(s_view==RECEIVE_DETAIL);check();snapshot("raw",wide,theme);
  press(INPUT_BTN_RIGHT);assert(s_view==RECEIVE_INFO);check();press(INPUT_BTN_OK);assert(s_view==RECEIVE_DETAIL);
  press(INPUT_BTN_BACK);assert(s_view==RECEIVE_LIST&&starts==started);history.is_full=false;
  press(INPUT_BTN_BACK);assert(s_view==RECEIVE_EXIT);press(INPUT_BTN_RIGHT);press(INPUT_BTN_OK);assert(next_screen==SCREEN_SUBGHZ_MENU);
  ui_subghz_receive_stop();assert(!running&&history.count==0);lv_screen_load(blank);lv_obj_delete(s_screen);
 }
 fail_start=true;ui_subghz_receive_open();assert(s_has_error&&!running&&s_animation_paused);press(INPUT_BTN_BACK);assert(next_screen==SCREEN_SUBGHZ_MENU);
 ui_subghz_receive_stop();assert(s_listening==NULL);lv_screen_load(blank);lv_obj_delete(s_screen);
 fail_start=false;ui_subghz_receive_open();assert(running&&s_listening!=NULL);
 lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_is_open&&!running&&s_listening==NULL&&s_empty==NULL);
 puts("PASS: Read list, stable selection, async pause, details, save retry, resume, full history and exit; portrait/landscape, black background with theme accents");
}
'''
source = WORK / "test.c"
source.write_text(NOTICE + code)
command = ["cc", "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
           "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I" + str(WORK), "-I" + str(BASE)]
for folder in (UI / "components/button/include", UI / "screens/subghz/include", APPS / "include",
               ROOT / "firmware_p4/components/Drivers/cc1101/include",
               ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(source), str(embedded), str(UI / "components/button/control_glyphs.c"), str(ROOT / "firmware_p4/components/Drivers/cc1101/cc1101_config.c"),
            str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
command += ["-I" + str(UI / "include")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], cwd=WORK, check=True, timeout=30)
for ppm in WORK.glob("*.ppm"):
    from PIL import Image
    rendered = Image.open(ppm)
    assert rendered.crop((8, 50, rendered.width - 20, 75)).getbbox(), f"Blank screen title: {ppm.name}"
    rendered.save(ppm.with_suffix(".png"))
    ppm.with_suffix(".png.license").write_text(NOTICE)
    ppm.with_suffix(".ppm.license").write_text(NOTICE)
