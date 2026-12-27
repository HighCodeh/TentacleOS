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

"""Render and exercise the production RFID screen with real LVGL."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import os
import subprocess
import sys
import time
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "rfid-native"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/rfid/rfid_menu_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)


for name in ("st7789.h", "buttons_gpio.h", "assets_manager.h", "led_control.h", "ui_manager.h", "header_ui.h",
             "lv_port_indev.h", "storage_assets.h", "haptic.h", "ui_feedback.h", "notify_ui.h"):
    write(name, "")
write("esp_err.h", """typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NOT_ALLOWED 0x10D
#define ESP_ERR_NOT_FINISHED 0x10C
#define ESP_ERR_NOT_SUPPORTED 0x106
""")
write("esp_attr.h", "#define EXT_RAM_BSS_ATTR\n")
write("esp_rom_crc.h", """#include <stdint.h>
uint16_t esp_rom_crc16_le(uint16_t seed,const uint8_t *data,uint32_t count);
""")
write("freertos/FreeRTOS.h", "")
write("freertos/task.h", "static inline void vTaskDelay(unsigned ticks){(void)ticks;}\n")
write("esp_log.h", """#define ESP_LOGD(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
""")
write("esp_heap_caps.h", """#include <assert.h>
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static bool fail_cursor;
static void *heap_caps_malloc(size_t size,int caps){assert(caps==3);return fail_cursor?NULL:malloc(size);}
static void *heap_caps_calloc(size_t n,size_t size,int caps){assert(caps==3);return calloc(n,size);}
static bool fail_history;
static void *heap_caps_realloc(void *p,size_t size,int caps){
 assert(caps==3&&size&&size<=32768);
 return fail_history?NULL:realloc(p,size);
}
static void heap_caps_free(void *p){free(p);}
""")
assets = ["contactless", "warning", *(f"wifi_icon_{i}" for i in range(4)),
          *(f"battery_{i}" for i in range(1, 5))]
for asset_name in assets:
    with Image.open(ROOT / f"firmware_p4/assets/icons/{asset_name}.png") as image:
        pixels = image.convert("RGBA").tobytes("raw", "BGRA")
        write(f"{asset_name}_asset.h",
              f"static const uint8_t {asset_name}_pixels[]={{" + ",".join(map(str,pixels)) + "};\n"
              f"static lv_image_dsc_t {asset_name}_asset={{.header={{.magic=LV_IMAGE_HEADER_MAGIC,"
              f".cf=LV_COLOR_FORMAT_ARGB8888,.w={image.width},.h={image.height},.stride={image.width*4}}},"
              f".data_size={len(pixels)},.data={asset_name}_pixels}};\n")

cjson = ROOT / "firmware_p4/managed_components/espressif__cjson/cJSON"
if not all((cjson / name).is_file() for name in ("cJSON.c", "cJSON.h")):
    raise SystemExit("RFID theme tests require the P4 managed espressif/cjson dependency.")
inter = ROOT / "firmware_p4/assets/fonts/Inter.bin"
write("rfid_font_path.h", "#define INTER_FIXTURE " + json.dumps(str(inter)) + "\n")
flash_themes = ROOT / "firmware_p4/assets/config/screen/screen_themes.conf"
write("rfid_theme_path.h", "#define FLASH_FIXTURE " + json.dumps(str(flash_themes)) + "\n")
sd_themes = WORK / "sdcard/themes"
amber = sd_themes / "Amber/theme.conf"
mint = sd_themes / "Mint/theme.json"
for path in (amber, mint):
    path.parent.mkdir(parents=True, exist_ok=True)
amber.write_text("".join("#" + line[2:] if line.startswith("//") else line
                         for line in NOTICE.splitlines(keepends=True)) + """[colors]
screen_base=302820
bg_primary=281812
bg_secondary=271808
bg_item_top=100902
bg_item_bot=30200A
text_main=FFFDF0
text_secondary=F1CBAB
border_accent=FFB547
border_selected=FBE887
border_inactive=564A21
border_interface=AA6931
""")
mint.write_text(json.dumps({"colors": {
    "screen_base": "08200B", "bg_primary": "173A2D", "bg_secondary": "09261C",
    "bg_item_top": "001511", "bg_item_bot": "04271C", "text_main": "060914",
    "text_secondary": "110721", "border_accent": "43EEBB", "border_inactive": "334D44",
    "border_interface": "2DC298",
}}))
mint.with_suffix(".json.license").write_text(NOTICE)

# Keep one deliberately light background in addition to the normalized firmware themes.
light = dict(screen_base=0xF4F6FA, bg_primary=0xFFFFFF, bg_secondary=0xE5EAFA,
             bg_item_top=0xFFFFFF, bg_item_bot=0xE5EAFA, text_main=0x101828,
             text_secondary=0x344054, border_accent=0x344CAA, border_selected=0x005B25,
             border_interface=0xBACCF0, border_inactive=0xB0B8C0, icon_info=0x101828)
write("rfid_palettes.h", "const ui_theme_t light_fixture={" +
      ",".join(f".{k}=lv_color_hex({v})" for k, v in light.items()) + "};\n")

points = ",".join(str(ord(c)) for c in bytes(range(128, 256)).decode("cp437"))
write("rfid_characters.h", "static const uint16_t extended[]={" + points + "};\n")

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
#include "rfid_service.h"
#include "rfid_config.h"
#include "rfid_config_fixture.h"
#include "rfid_characters.h"
#include "keyboard_ui.h"
#include "msgbox_ui.h"
#include "tos_config.h"
#include "rfid_theme_path.h"
tos_config_screen_t g_config_screen;
static unsigned unloads, asset_dirs;
static bool storage_assets_is_mounted(void){return true;}
static void assets_unload_sd(void){unloads++;}
static int assets_load_from_sd(const char *dir,const char *base){
 assert(!strncmp(dir,"/sdcard/themes/",15)&&!strncmp(base,"/assets/",8));
 asset_dirs++;
 return 0;
}
static void assets_manager_warm(const char *base){(void)base;assert(false);}
static FILE *open_palette(const char *path,const char *mode){
 assert(!strcmp(mode,"r"));
 if(!strcmp(path,FLASH_CONFIG_THEMES))return fopen(FLASH_FIXTURE,mode);
 assert(!strncmp(path,"/sdcard/themes/",15)&&!strstr(path,".."));
 return fopen(path+1,mode);
}
#define TAG fixture_theme_tag
#define fopen open_palette
#include "ui_theme.c"
#undef fopen
#undef TAG
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE};
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT};
typedef struct {int action,button;} input_event_t;
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
#define NOTIFY_WARNING 1
static void (*handler)(const input_event_t *,void *);
static unsigned requests,stops,notifications;
static unsigned prepare_calls,prepare_detaches;
static int prepare_error,prepare_status_error;
static bool hold_prepare;
static rfid_service_snapshot_t prepare_status;
static int destination;
static bool reject_request,reject_adjust;
static unsigned adjustments;
static rfid_service_drive_t next_drive;
static char notice[96];
static rfid_service_snapshot_t fixture_status;
static rfid_service_request_t last_request;
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx){assert(!ctx);handler=cb;}
"""+manager[a:b]+r"""
void ui_rfid_menu_open(void);
void ui_rfid_menu_stop(void);
static bool block_navigation;
static screen_id_t current_screen_id;
static char *source_name;
static void ui_switch_screen(int screen){
 if(block_navigation)return;
 destination=screen;
 current_screen_id=screen;
 if(screen==SCREEN_RFID_MENU){
  if(source_name)memset(source_name,0,strlen(source_name));
  ui_rfid_menu_open();
 }else if(screen==SCREEN_FILES)ui_rfid_menu_stop();
}
esp_err_t rfid_file_entry_folder(const char *entry,char *folder,size_t capacity){
 assert(capacity==RFID_FILE_NAME_SIZE);
 if(!entry||strlen(entry)>=capacity||strstr(entry,".."))return ESP_ERR_INVALID_ARG;
 strcpy(folder,entry);return ESP_OK;
}
esp_err_t rfid_file_entry_name(const char *entry,char *name,size_t capacity){
 assert(capacity==RFID_FILE_NAME_SIZE);
 if(!entry||strchr(entry,'/'))return ESP_ERR_INVALID_ARG;
 snprintf(name,capacity,"%s",entry);
 return ESP_OK;
}
static bool is_input_locked;
static bool ui_input_is_locked(void){return is_input_locked;}
static void ui_feedback(int value){assert(value==UI_FB_NAV||value==UI_FB_SELECT);}
"""
manager_source = (UI / "ui_manager.c").read_text()
code += manager_source[manager_source.index("void ui_screen_load(lv_obj_t *scr) {"):
                       manager_source.index("screen_id_t ui_current_screen(void) {")]
code += "static lv_group_t *main_group;\n"
for name in assets:
    code += f'#include "{name}_asset.h"\n'
code += "static lv_image_dsc_t *assets_get(const char *path){\n"
for name in assets:
    code += f' if(!strcmp(path,"/assets/icons/{name}.bin"))return &{name}_asset;\n'
code += r"""
 return NULL;
}
static void notify(int type,const char *message){assert(type==NOTIFY_WARNING&&message);snprintf(notice,sizeof(notice),"%s",message);notifications++;}
static const char *esp_err_to_name(esp_err_t error){(void)error;return "ESP_ERR_INVALID_STATE";}
static int suggestion_error;
static rfid_name_style_t requested_style;
esp_err_t rfid_service_suggest_name_style(rfid_protocol_id_t protocol,rfid_name_style_t style,
                                           char *out,size_t size){
 const rfid_protocol_info_t *info=rfid_protocol_info(protocol);
 assert(info&&size==RFID_FILE_NAME_SIZE&&style<RFID_NAME_COUNT);
 requested_style=style;
 if(suggestion_error)return suggestion_error;
 if(!style)snprintf(out,size,"%s_A5B607D8.rfid",info->name);
 else snprintf(out,size,"Example_%d.rfid",style);
 return ESP_OK;
}
esp_err_t rfid_service_start(const rfid_service_request_t *req,uint32_t *ticket){
 assert(req->client==RFID_CLIENT_UI);
 if(req->operation==RFID_OPERATION_PREPARE){
  assert(req->protocol==RFID_PROTOCOL_AUTO&&!req->timeout_ms&&!req->target&&!req->record.length);
  assert(!req->include_folders&&!*req->name&&!*req->destination&&!*req->folder);
  assert(!req->drive.frequency_hz&&!req->drive.duty_permille&&!prepare_status.ticket);
  *ticket=0;++prepare_calls;
  if(prepare_error)return prepare_error;
  if(reject_request||fixture_status.active)return ESP_ERR_INVALID_STATE;
  *ticket=UINT32_MAX-prepare_calls;
  prepare_status=(rfid_service_snapshot_t){.ticket=*ticket,.operation=RFID_OPERATION_PREPARE,
        .stage=hold_prepare?RFID_STAGE_STARTING:RFID_STAGE_DONE,.active=hold_prepare};
  return ESP_OK;
 }
 assert(!prepare_status.ticket);
 if(!strcmp(req->name,"日本.rfid"))return ESP_ERR_NOT_SUPPORTED;
 if(reject_request||fixture_status.active)return ESP_ERR_INVALID_STATE;
 last_request=*req;*ticket=++requests;fixture_status=(rfid_service_snapshot_t){.ticket=*ticket,.operation=req->operation,.stage=RFID_STAGE_STARTING,.active=true};
 if(req->operation==RFID_OPERATION_INFO){
   assert(rfid_protocol_describe(&req->record,fixture_status.report,sizeof(fixture_status.report))==ESP_OK);
 }else if(req->operation==RFID_OPERATION_LAYOUT){
   assert(rfid_protocol_describe_layout(req->protocol,fixture_status.report,sizeof(fixture_status.report))==ESP_OK);
 }else if(req->operation==RFID_OPERATION_CONFIG){
   lf_rfid_rmt_pulse_t p[110];
   size_t count=config_response(p,32,true,0x12008F,-1,false,true);
   rfid_config_decoder_t decoder={0};
   assert(rfid_config_feed(&decoder,p,count)==ESP_OK);
   assert(rfid_config_describe(&decoder,fixture_status.report,sizeof(fixture_status.report))==ESP_OK);
 }
 return ESP_OK;
}
esp_err_t rfid_service_adjust(rfid_client_t client,uint32_t ticket,const rfid_service_drive_t *drive){
 assert(client==RFID_CLIENT_UI&&ticket==fixture_status.ticket&&fixture_status.operation==RFID_OPERATION_TUNE);
 assert(fixture_status.active&&drive&&drive->frequency_hz>=62500&&drive->frequency_hz<=140000&&
        drive->duty_permille>=100&&drive->duty_permille<=900);
 if(reject_adjust||fixture_status.stage!=RFID_STAGE_READING)return ESP_ERR_INVALID_STATE;
 fixture_status.adjustment_window=fixture_status.field.windows+1;
 next_drive=*drive;adjustments++;return ESP_OK;
}
esp_err_t rfid_service_stop(uint32_t ticket){assert(ticket==fixture_status.ticket);stops++;fixture_status.stage=RFID_STAGE_STOPPING;return ESP_OK;}
esp_err_t rfid_service_detach(uint32_t ticket){
 if(ticket&&ticket==prepare_status.ticket){
  prepare_status=(rfid_service_snapshot_t){0};++prepare_detaches;return ESP_OK;
 }
 if(ticket!=fixture_status.ticket)return ESP_ERR_NOT_FOUND;
 if(fixture_status.active)stops++;
 fixture_status.ticket=0;
 return ESP_OK;
}
esp_err_t rfid_service_status(uint32_t ticket,rfid_service_snapshot_t *out){
 if(ticket&&ticket==prepare_status.ticket){
  if(prepare_status_error)return prepare_status_error;
  *out=prepare_status;return ESP_OK;
 }
 if(ticket!=fixture_status.ticket)return ESP_ERR_NOT_FOUND;
 *out=fixture_status;return ESP_OK;
}
static bool left_button_is_down(void){return false;}
static bool right_button_is_down(void){return false;}
static bool ok_button_is_down(void){return false;}
static bool back_button_is_down(void){return false;}
static void ui_input_consume_gesture(void){}
static void ui_input_lock(uint32_t duration){(void)duration;}
static void led_signal_warning(void){}
static void led_signal_error(void){}
"""
# A queued theme change goes through real LVGL and reopens the RFID screen.
code += manager_source[manager_source.index("void ui_relayout_current_screen(void) {"):
                       manager_source.index("void ui_manager_relayout_current(void) {")]
code += r"""
#include "tos_storage_paths.h"
static unsigned theme_saves,theme_infos;
static esp_err_t save_result;
static bool ui_acquire(void){return true;}
static void ui_release(void){}
static void led_signal_info(void){theme_infos++;}
esp_err_t tos_config_save(const char *path,const char *module){
 assert(!strcmp(path,TOS_PATH_CONFIG_SCREEN)&&!strcmp(module,"screen"));
 theme_saves++;return save_result;
}
static size_t copy_theme_name(char *target,const char *source,size_t capacity){
 assert(strlen(source)<capacity);strcpy(target,source);return strlen(source);
}
#define strlcpy copy_theme_name
#define TAG fixture_link_theme_tag
#define s_ticket theme_ticket
#include "host_link_theme.c"
#undef s_ticket
#undef TAG
#undef strlcpy
"""
# Use the production status widgets, refresh timer and deletion callbacks.
# The clock, radio status, mount and battery readings stay on the host.
header = (UI / "components/header/header_ui.c").read_text()
code += r"""
#include "rfid_font_path.h"
#define LCD_V_RES 320
#define TAG fixture_header_tag
static const char *TAG="HEADER_UI";
typedef struct {bool valid,present,charging,vbus_present;int soc;} battery_snapshot_t;
static bool s_sd_mounted;
static void sd_cd_ensure_configured(void){}
static bool vfs_sdcard_is_mounted(void){return true;}
static bool bluetooth_service_is_running_cached(void){return false;}
static bool bluetooth_visible(void){return true;}
static bool wifi_service_is_active(void){return true;}
static bool wifi_service_is_connected(void){return true;}
static battery_snapshot_t battery_display_snapshot(void){
 return (battery_snapshot_t){.valid=true,.present=true,.soc=76};
}
static bool sys_time_format_local(char *out,size_t size,const char *format){
 assert(!strcmp(format,"%H:%M"));snprintf(out,size,"12:30");return true;
}
static void *font_open(lv_fs_drv_t *driver,const char *path,lv_fs_mode_t mode){
 (void)driver;assert(mode==LV_FS_MODE_RD&&!strcmp(path,"assets/fonts/Inter.bin"));
 return fopen(INTER_FIXTURE,"rb");
}
static lv_fs_res_t font_close(lv_fs_drv_t *driver,void *file){
 (void)driver;return fclose(file)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;
}
static lv_fs_res_t font_read(lv_fs_drv_t *driver,void *file,void *buffer,uint32_t count,uint32_t *out){
 (void)driver;*out=fread(buffer,1,count,file);return ferror(file)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;
}
static lv_fs_res_t font_seek(lv_fs_drv_t *driver,void *file,uint32_t pos,lv_fs_whence_t origin){
 (void)driver;
 int where=origin==LV_FS_SEEK_SET?SEEK_SET:origin==LV_FS_SEEK_CUR?SEEK_CUR:SEEK_END;
 return fseek(file,pos,where)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;
}
static lv_fs_res_t font_tell(lv_fs_drv_t *driver,void *file,uint32_t *out){
 (void)driver;long pos=ftell(file);if(pos<0)return LV_FS_RES_UNKNOWN;
 *out=pos;return LV_FS_RES_OK;
}
static void register_header_font(void){
 static lv_fs_drv_t driver;lv_fs_drv_init(&driver);
 driver.letter='A';driver.open_cb=font_open;driver.close_cb=font_close;
 driver.read_cb=font_read;driver.seek_cb=font_seek;driver.tell_cb=font_tell;
 lv_fs_drv_register(&driver);
}
"""
code += "\n".join(line for line in header.splitlines() if line.startswith(
    ("#define HEADER_HEIGHT", "#define HEADER_ACTIVE_TINT_HEX", "#define STATUS_POLL_MS",
     "#define WIFI_ANIM_MS", "#define BATTERY_"))) + "\n"
for start, end in (("static lv_obj_t *bt_img_ref", "static bool s_cd_configured"),
                   ("static void apply_active_tint(", "static bool bluetooth_visible("),
                   ("static void header_sync_ble_icon(", "static void sd_cd_isr("),
                   ("static void set_card_icon_shown(", "static void fmt_bytes("),
                   ("static void battery_apply(void);", "bool header_ui_sd_usage(")):
    code += header[header.index(start):header.index(end)]
code += header[header.index("static lv_font_t *inter_font"):]+ "\n#undef TAG\n"
for name in ("components/message_box/msgbox_ui.c", "components/button/control_glyphs.c", "components/button/control_skin_ui.c", "components/button/button_ui.c",
             "components/scroll/ui_scroll.c", "components/file_icon/file_icon_ui.c",
             "components/list/ui_list.c", "components/toggle/toggle_ui.c",
             "components/intensity_bar/intensity_bar_ui.c", "components/chrome/ui_chrome.c",
             "components/menu_component/menu_component_ui.c"):
    path = UI / name
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code += f"""
#undef FOOTER_H
#define TAG fixture_keyboard_tag
#define s_screen keyboard_screen
#define s_page keyboard_page
#define deleted keyboard_deleted
#define submit keyboard_submit
#include "{UI / 'components/keyboard/keyboard_ui.c'}"
#undef submit
#undef deleted
#undef s_page
#undef s_screen
#undef TAG
"""
code += r"""
static bool fail_timer,fail_screen,fail_menu,fail_card,fail_row,fail_empty,fail_retry;
static button_ui_t make_button(lv_obj_t *root,lv_coord_t w,lv_coord_t h,const char *text,
                               const char *icon,const lv_color_t *color){
 if(fail_retry&&(!strcmp(text,"Retry")||!strcmp(text,"File info")))return (button_ui_t){0};
 return button_ui_create(root,w,h,text,icon,color);
}
#define button_ui_create make_button
static lv_obj_t *make_empty(lv_obj_t *root,const char *title,const char *detail,file_icon_kind_t icon){
 return fail_empty?NULL:ui_list_empty_create(root,title,detail,icon);
}
#define ui_list_empty_create make_empty
static lv_obj_t *make_row(menu_component_t *menu,const char *icon,const char *label){return fail_row?NULL:menu_component_add_item(menu,icon,label);}
#define menu_component_add_item make_row
static lv_obj_t *make_selector(menu_component_t *menu,const char *icon,const char *label,const char *value){
 return fail_row?NULL:menu_component_add_selector(menu,icon,label,value);
}
#define menu_component_add_selector make_selector
static lv_obj_t *make_screen(void){return fail_screen?NULL:ui_chrome_screen_create();}
static menu_component_t make_menu(lv_obj_t *root,const char *title,const char *icon){return fail_menu?(menu_component_t){0}:menu_component_create(root,title,icon);}
static lv_obj_t *test_card;
static bool fail_event_touch;
static lv_obj_t *make_card(lv_obj_t *root,int width,int height){
 test_card=fail_card?NULL:control_skin_card_create(root,width,height);
 return test_card;
}
static lv_event_dsc_t *make_event(lv_obj_t *obj,lv_event_cb_t cb,lv_event_code_t event,void *context){
 if(fail_event_touch&&obj==test_card&&event==LV_EVENT_CLICKED)return NULL;
 return lv_obj_add_event_cb(obj,cb,event,context);
}
#define lv_obj_add_event_cb make_event
#define ui_chrome_screen_create make_screen
#define menu_component_create make_menu
#define control_skin_card_create make_card
static lv_timer_t *make_timer(lv_timer_cb_t cb,uint32_t period,void *data){return fail_timer?NULL:lv_timer_create(cb,period,data);}
#define lv_timer_create make_timer
"""
code += f'#include "{UI / "screens/rfid/rfid_menu_ui.c"}"\n#undef lv_timer_create\n#undef lv_obj_add_event_cb\n#undef ui_chrome_screen_create\n#undef menu_component_create\n#undef control_skin_card_create\n#undef menu_component_add_item\n#undef menu_component_add_selector\n#undef ui_list_empty_create\n#undef button_ui_create\n'
policy = (UI / "components/power_policy/power_policy.c").read_text()
code += r"""
static unsigned shutdown_errors, shutdown_labels, fail_shutdown_label, display_off;
static bool fail_shutdown_screen;
static lv_obj_t *new_shutdown_screen(lv_obj_t *parent) {
  return fail_shutdown_screen ? NULL : lv_obj_create(parent);
}
static lv_obj_t *new_shutdown_label(lv_obj_t *parent) {
  return ++shutdown_labels == fail_shutdown_label ? NULL : lv_label_create(parent);
}
static void lcd_apply_brightness(int value) { assert(!value); }
static void lcd_display_sleep(bool sleep) { assert(sleep); ++display_off; }
static lv_timer_t *power_timer;
#define s_timer power_timer
#define led_signal_error() (++shutdown_errors)
#define lv_obj_create new_shutdown_screen
#define lv_label_create new_shutdown_label
#define lv_timer_create make_timer
"""
code += "\n".join(line for line in policy.splitlines() if line.startswith((
    "#define SHUTDOWN_", "#define DISPLAY_OFF_DELAY_MS ", "static esp_err_t s_lf_shutdown_status",
    "static bool s_is_lf_unmount_pending", "static bool s_is_unmount_failed",
    "static lv_obj_t *s_usb_shutdown_detail"))) + "\n"
code += policy[policy.index("static void shutdown_display_off_cb("):policy.index("static bool external_power_present(")]
code += policy[policy.index("static void update_shutdown_detail("):policy.index("static void poll_lf_shutdown(")]
code += r"""
#undef lv_obj_create
#undef lv_label_create
#undef lv_timer_create
#undef led_signal_error
#undef s_timer
static void settle(void){
 for(unsigned i=0;i<20;i++){
  lv_tick_inc(20);lv_timer_handler();
  lv_obj_update_layout(lv_screen_active());
 }
}
static void send_key(int action,int button){
 input_event_t event={action,button};handler(&event,NULL);settle();
}
static void key(int button){send_key(INPUT_ACTION_PRESS,button);}
static unsigned flushed_frames;
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *data){
 assert(area&&data&&area->x1>=0&&area->y1>=0&&area->x2>=area->x1&&area->y2>=area->y1);
 assert(area->x2<lv_display_get_horizontal_resolution(display));
 assert(area->y2<lv_display_get_vertical_resolution(display));
 if(lv_display_flush_is_last(display))flushed_frames++;
 lv_display_flush_ready(display);
}
static void check_display(lv_obj_t *root){
 assert(root==lv_screen_active());
 lv_display_t *display=lv_obj_get_display(root);
 unsigned before=flushed_frames;
 lv_display_enable_invalidation(display,true);
 lv_obj_update_layout(root);lv_obj_invalidate(root);lv_refr_now(display);
 assert(flushed_frames>before);
 lv_display_enable_invalidation(display,false);
}
static void snapshot_from(lv_obj_t *root,const char *name,unsigned wide,unsigned palette){
 assert(root==lv_screen_active());
 lv_obj_update_layout(root);lv_draw_buf_t *shot=lv_snapshot_take(root,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[90];snprintf(path,sizeof(path),"%s-%u-%u.ppm",name,wide,palette);FILE *file=fopen(path,"wb");assert(file);
 fprintf(file,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 uint8_t line[320*3];
 assert(shot->header.w==(wide?320:240)&&shot->header.h==(wide?240:320));
 for(unsigned y=0;y<shot->header.h;y++){
  const uint8_t *pixels=shot->data+y*shot->header.stride;
  for(unsigned x=0;x<shot->header.w*3U;x+=3U){
   line[x]=pixels[x+2];line[x+1]=pixels[x+1];line[x+2]=pixels[x];
  }
  assert(fwrite(line,3,shot->header.w,file)==shot->header.w);
 }
 assert(!fclose(file));lv_draw_buf_destroy(shot);
}
static void snapshot(const char *name,unsigned wide,unsigned palette){
 snapshot_from(s_screen,name,wide,palette);
}
static void inside(lv_obj_t *child,lv_obj_t *parent){
 lv_area_t a,b;lv_obj_get_coords(child,&a);lv_obj_get_coords(parent,&b);
 if(!(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2)) fprintf(stderr,"bounds page=%d child=[%d,%d,%d,%d] parent=[%d,%d,%d,%d]\n",s_view,a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
 assert(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2);
}

static lv_obj_t *find_label(lv_obj_t *root,const char *text);
static bool has_text(lv_obj_t *root,const char *needle){return find_label(root,needle)!=NULL;}
static void check_shutdown(unsigned wide, unsigned palette) {
  const char *screens[] = {"rfid-off-wait", "rfid-off-retry", "rfid-off-storage",
                           "rfid-off-done", "rfid-off-no-timer"};
  const char *messages[] = {"Mantenha", "Falha ao desligar RFID", "microSD",
                            "Desconecte", "temporizador"};
  const esp_err_t states[] = {ESP_ERR_NOT_FINISHED, ESP_FAIL, ESP_OK, ESP_OK,
                               ESP_ERR_NOT_FINISHED};
  assert(!s_usb_shutdown_detail && !s_is_open && !s_timer);
  unsigned errors = shutdown_errors, dark = display_off;
  show_shutdown_screen(true, "USB");
  settle();
  lv_obj_t *screen = lv_screen_active();
  assert(screen && s_usb_shutdown_detail && lv_obj_get_child_count(screen) == 2);
  lv_obj_t *title = lv_obj_get_child(screen, 0);
  assert(has_text(title, "Desligando"));
  assert(lv_color_eq(lv_obj_get_style_bg_color(screen, 0), current_theme.screen_base));
  assert(lv_color_eq(lv_obj_get_style_text_color(title, 0), current_theme.text_main));
  assert(lv_color_eq(lv_obj_get_style_text_color(s_usb_shutdown_detail, 0), current_theme.text_secondary));
  lv_timer_t *policy_tick = lv_timer_create_basic();
  assert(policy_tick);
  lv_timer_pause(policy_tick);
  for (unsigned i = 0; i < sizeof(states)/sizeof(*states); ++i) {
    power_timer = i == 4 ? NULL : policy_tick;
    s_lf_shutdown_status = states[i];
    s_is_lf_unmount_pending = i == 0;
    s_is_unmount_failed = i == 2;
    update_shutdown_detail();
    settle();
    assert(has_text(screen, messages[i]) && !has_text(screen, "Estado salvo"));
    assert(has_text(screen, "Desconecte") == (i == 3));
    inside(title, screen);
    inside(s_usb_shutdown_detail, screen);
    lv_area_t a,b;
    lv_obj_get_coords(title,&a);
    lv_obj_get_coords(s_usb_shutdown_detail,&b);
    assert(a.y2 < b.y1 && lv_obj_get_scroll_bottom(screen) <= 0 && lv_obj_get_scroll_right(screen) <= 0);
    snapshot_from(screen,screens[i],wide,palette);
  }
  lv_timer_delete(policy_tick);
  lv_obj_delete(screen);
  assert(!s_usb_shutdown_detail);
  update_shutdown_detail();
  show_shutdown_screen(false, "Bateria esgotada");
  settle();
  screen = lv_screen_active();
  assert(!s_usb_shutdown_detail && has_text(screen, "Bateria esgotada"));
  assert(has_text(screen, "Cortando") && !has_text(screen, "Desconecte"));
  inside(lv_obj_get_child(screen,1),screen);
  snapshot_from(screen,"rfid-off-battery",wide,palette);
  lv_tick_inc(DISPLAY_OFF_DELAY_MS);
  settle();
  assert(display_off == dark+1 && shutdown_errors == errors);
  lv_obj_delete(screen);
  fail_timer = true;
  show_shutdown_screen(false, NULL);
  fail_timer = false;
  settle();
  assert(display_off == dark+2 && shutdown_errors == errors+1);
  assert(has_text(lv_screen_active(), "Cortando"));
  lv_obj_delete(lv_screen_active());
  for (unsigned i = 1; i <= 2; ++i) {
    shutdown_labels = 0;
    fail_shutdown_label = i;
    show_shutdown_screen(true, "USB");
    update_shutdown_detail();
    settle();
    assert(shutdown_errors == errors+1+i && lv_obj_get_child_count(lv_screen_active()) == 1);
    assert((s_usb_shutdown_detail != NULL) == (i == 1));
    lv_obj_delete(lv_screen_active());
    assert(!s_usb_shutdown_detail);
  }
  fail_shutdown_label = 0;
  fail_shutdown_screen = true;
  show_shutdown_screen(false, NULL);
  fail_shutdown_screen = false;
  assert(shutdown_errors == errors+4 && display_off == dark+3 && !s_usb_shutdown_detail);
}
static void answer(bool yes){
 settle();assert(msgbox_is_open()&&msgbox_timer&&current_cb&&btn_count==2&&!btn_confirms[btn_sel]);
 inside(panel,s_screen);inside(btn_objs[0],panel);inside(btn_objs[1],panel);
 do_close(yes);settle();
}
static void choose(int index){menu_component_select(&s_menu,index);key(INPUT_BTN_OK);}
static void complete(bool record){
 if(rfid_service_is_raw_analysis(fixture_status.operation)){
  if(fixture_status.operation==RFID_OPERATION_RAW_PAIR)fixture_status.raw.part=RFID_RAW_PART_PSK;
  if(!fixture_status.raw.size)fixture_status.raw.size=26;
  fixture_status.raw.offset=fixture_status.raw.size;
 }
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_DONE;fixture_status.has_record=record;
 fixture_status.record=record?(rfid_protocol_record_t){.protocol=0,.length=5,.data={1,2,3,4,5}}:(rfid_protocol_record_t){0};
 tick(s_timer);
}
static void complete_load(void){
 assert(last_request.operation==RFID_OPERATION_LOAD);
 complete(true);
 assert(s_view==RFID_VIEW_RECORD && s_has_file && !s_is_job_active && !msgbox_is_open());
 assert(!strcmp(s_name,last_request.name) && s_menu.selected==0);
 settle();
}
static void enter_text(const char *text){
 assert(keyboard_is_open()&&s_text);
 lv_textarea_set_text(s_text,text);
 keyboard_submit();
 assert(!keyboard_is_open());
 settle();
}

static lv_obj_t *find_label(lv_obj_t *root,const char *text){
 if(lv_obj_check_type(root,&lv_label_class)&&strstr(lv_label_get_text(root),text))return root;
 for(uint32_t i=0;i<lv_obj_get_child_count(root);++i){
  lv_obj_t *match=find_label(lv_obj_get_child(root,i),text);
  if(match)return match;
 }
 return NULL;
}
static void check_estimates(const char *hz, const char *duty) {
 const char *expected[] = {hz, duty};
 lv_obj_update_layout(s_screen);
 for (unsigned row = TUNE_ESTIMATED_HZ; row <= TUNE_ESTIMATED_DUTY; ++row) {
  lv_obj_t *label = s_menu.val_labels[row];
  const char *text = expected[row - TUNE_ESTIMATED_HZ];
  assert(label && !strcmp(lv_label_get_text(label), text));
  lv_point_t size;
  lv_text_get_size(&size, text, lv_obj_get_style_text_font(label, 0),
                   lv_obj_get_style_text_letter_space(label, 0), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  assert(size.x <= lv_obj_get_content_width(label) && size.y <= lv_obj_get_content_height(label));
  inside(label, s_menu.items[row]);
 }
}
static void check_measurements(unsigned wide,unsigned palette){
 unsigned count=requests;
 choose(EXTRA_FIELD);
 assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_FIELD&&!last_request.drive.frequency_hz);
 assert(last_request.timeout_ms==5000&&last_request.protocol==RFID_PROTOCOL_AUTO);
 assert(has_text(s_screen,"Passive detection"));
 fixture_status.stage=RFID_STAGE_READING;
 fixture_status.field=(rfid_service_field_t){.windows=1,.has_carrier=true,.measured_hz=125010,.data_edges=4};
 tick(s_timer);settle();
 assert(has_text(s_screen,"Present")&&has_text(s_screen,"125010 Hz"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-field",wide,palette);
 fixture_status.field=(rfid_service_field_t){.windows=50};tick(s_timer);
 assert(has_text(s_screen,"Absent"));
 strcpy(fixture_status.report,"External field\nSamples  50\nIn band  1\nLast window  100 ms\nField  Absent\nMeasured  0 Hz\nData edges  0\nPassive only");
 complete(false);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"Passive only"));
 key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_FIELD);
 choose(EXTRA_TUNE);
 assert(s_view==RFID_VIEW_TUNE&&requests==count+1&&s_menu.item_count==TUNE_APPLIED);
 assert(has_text(s_screen,"Start field for 15 s")&&has_text(s_screen,"125000")&&has_text(s_screen,"50.0%"));
 snapshot("rfid-tune",wide,palette);
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_OK);send_key(INPUT_ACTION_REPEAT,INPUT_BTN_BACK);
 send_key(INPUT_ACTION_RELEASE,INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_TUNE&&requests==count+1&&!s_is_job_active);
 key(INPUT_BTN_DOWN);key(INPUT_BTN_RIGHT);assert(s_drive.frequency_hz==125500);
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_RIGHT);assert(s_drive.frequency_hz==126000);
 send_key(INPUT_ACTION_RELEASE,INPUT_BTN_RIGHT);assert(s_drive.frequency_hz==126000);
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_LEFT);assert(s_drive.frequency_hz==125500);
 key(INPUT_BTN_LEFT);assert(s_drive.frequency_hz==125000);
 choose(TUNE_DUTY);assert(s_drive.duty_permille==510);
 choose(TUNE_STEP);choose(TUNE_FREQUENCY);assert(s_drive.frequency_hz==125001);
 choose(TUNE_STEP);choose(TUNE_FREQUENCY);assert(s_drive.frequency_hz==125000);
 choose(TUNE_STEP);choose(TUNE_DUTY);assert(s_drive.duty_permille==500);
 choose(TUNE_STEP);
 assert(has_text(s_menu.items[TUNE_DIVIDER],"640")&&has_text(s_menu.items[TUNE_HIGH],"128"));
 check_estimates("125000.0000","50.0000%");
 choose(TUNE_DIVIDER);assert(s_drive.frequency_hz==123077&&has_text(s_menu.items[TUNE_DIVIDER],"650"));
 key(INPUT_BTN_LEFT);assert(s_drive.frequency_hz==125000);
 choose(TUNE_STEP);choose(TUNE_DIVIDER);
 assert(s_drive.frequency_hz==124805&&has_text(s_menu.items[TUNE_DIVIDER],"641"));
 lv_obj_send_event(s_menu.items[TUNE_HIGH],LV_EVENT_CLICKED,NULL);settle();
 assert(s_drive.duty_permille==504&&has_text(s_menu.items[TUNE_HIGH],"129"));
 check_estimates("124804.9922","50.3906%");
 menu_component_select(&s_menu,TUNE_ESTIMATED_HZ);settle();snapshot("rfid-tune-preview",wide,palette);
 choose(TUNE_STEP);choose(TUNE_HIGH);choose(TUNE_DIVIDER);
 assert(s_drive.frequency_hz==125000&&s_drive.duty_permille==500);
 choose(TUNE_STEP);choose(TUNE_HIGH);assert(s_drive.duty_permille==461);
 choose(TUNE_STEP);choose(TUNE_HIGH);assert(s_drive.duty_permille==500);
 s_drive.frequency_hz=0;paint_tuning();choose(TUNE_DIVIDER);
 assert(!strcmp(notice,"Invalid timer settings")&&has_text(s_menu.items[TUNE_HIGH],"--"));
 s_drive.frequency_hz=125000;paint_tuning();
 assert(requests==count+1&&!s_is_job_active);
 for(int i=0;i<200;i++){change_tuning(TUNE_FREQUENCY,-1);change_tuning(TUNE_DUTY,-1);}
 assert(s_drive.frequency_hz==62500&&s_drive.duty_permille==100);
 check_estimates("62500.0000","10.1562%");
 for(int i=0;i<200;i++){change_tuning(TUNE_FREQUENCY,1);change_tuning(TUNE_DUTY,1);}
 assert(s_drive.frequency_hz==140000&&s_drive.duty_permille==900);
 change_tuning(TUNE_DIVIDER,-1);change_tuning(TUNE_HIGH,1);
 assert(s_drive.frequency_hz==140000&&s_drive.duty_permille==900);
 settle();
 assert(has_text(s_menu.items[TUNE_DIVIDER],"571")&&has_text(s_menu.items[TUNE_HIGH],"230"));
 check_estimates("140105.0788","89.8438%");
 menu_component_select(&s_menu,TUNE_ESTIMATED_DUTY);settle();snapshot("rfid-tune-limit",wide,palette);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_TUNE);
 choose(EXTRA_TUNE);
 reject_request=true;choose(TUNE_ACTION);assert(s_view==RFID_VIEW_TUNE&&!s_is_job_active);reject_request=false;
 assert(!strcmp(notice,"RFID busy"));
 count=adjustments;
 lv_obj_send_event(s_menu.items[TUNE_ACTION],LV_EVENT_CLICKED,NULL);settle();
 assert(s_view==RFID_VIEW_TUNING&&last_request.operation==RFID_OPERATION_TUNE&&last_request.timeout_ms==15000);
 assert(s_menu.item_count==TUNE_ROW_COUNT&&s_menu.selected==TUNE_ACTION&&s_waiting_for_setting);
 assert(has_text(s_menu.items[TUNE_TIMER_HZ],"--")&&has_text(s_menu.items[TUNE_TIMER_DUTY],"--"));
 assert(last_request.drive.frequency_hz==140000&&last_request.drive.duty_permille==900);
 unsigned stops_before_repeat=stops;
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_OK);send_key(INPUT_ACTION_REPEAT,INPUT_BTN_BACK);
 send_key(INPUT_ACTION_RELEASE,INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_TUNING&&s_is_job_active&&stops==stops_before_repeat);
 key(INPUT_BTN_DOWN);key(INPUT_BTN_LEFT);assert(adjustments==count&&s_drive.frequency_hz==140000);
 fixture_status.stage=RFID_STAGE_READING;
 fixture_status.field=(rfid_service_field_t){.windows=1,.drive=last_request.drive,.has_carrier=true,.timer={140105,898},.measured_hz=139990,.data_edges=42};
 tick(s_timer);settle();
 assert(!s_waiting_for_setting&&has_text(s_menu.items[TUNE_ACTION],"139990 Hz"));
 assert(has_text(s_menu.items[TUNE_TIMER_HZ],"140105")&&has_text(s_menu.items[TUNE_TIMER_DUTY],"89.8%"));
 key(INPUT_BTN_LEFT);
 assert(adjustments==count+1&&next_drive.frequency_hz==139500&&s_waiting_for_setting);
 assert(has_text(s_menu.items[TUNE_APPLIED],"140000")&&has_text(s_menu.items[TUNE_FREQUENCY],"139500"));
 snapshot("rfid-tune-pending",wide,palette);
 reject_adjust=true;key(INPUT_BTN_LEFT);reject_adjust=false;
 assert(!strcmp(notice,"Adjustment refused")&&adjustments==count+1&&s_drive.frequency_hz==139500);
 key(INPUT_BTN_DOWN);key(INPUT_BTN_LEFT);
 assert(adjustments==count+2&&next_drive.duty_permille==890);
 fixture_status.field.drive=next_drive;fixture_status.field.windows=2;fixture_status.field.measured_hz=139490;
 fixture_status.field.timer=(rfid_service_drive_t){139616,891};
 tick(s_timer);settle();assert(!s_waiting_for_setting&&has_text(s_screen,"139490"));
 snapshot("rfid-tuning",wide,palette);
 choose(TUNE_TIMER_DUTY);
 assert(has_text(s_menu.items[TUNE_TIMER_DUTY],"89.1%")&&has_text(s_menu.items[TUNE_APPLIED_DUTY],"89.0%"));
 snapshot("rfid-tune-timer",wide,palette);
 choose(TUNE_WINDOWS);assert(adjustments==count+2);
 snapshot("rfid-tuning-end",wide,palette);
 reject_adjust=true;choose(TUNE_DIVIDER);reject_adjust=false;
 assert(adjustments==count+2&&s_drive.frequency_hz==139500&&!s_waiting_for_setting);
 choose(TUNE_DIVIDER);
 assert(adjustments==count+3&&next_drive.frequency_hz==137221&&next_drive.duty_permille==890);
 assert(s_waiting_for_setting&&has_text(s_menu.items[TUNE_DIVIDER],"583"));
 assert(has_text(s_menu.items[TUNE_TIMER_HZ],"139616"));
 check_estimates("137221.2693","89.0625%");
 fixture_status.field.drive=next_drive;fixture_status.field.timer.frequency_hz=137221;
 fixture_status.field.windows=3;tick(s_timer);settle();
 assert(!s_waiting_for_setting&&has_text(s_menu.items[TUNE_TIMER_HZ],"137221"));
 menu_component_select(&s_menu,TUNE_DUTY);
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_LEFT);
 assert(next_drive.duty_permille==880&&adjustments==count+4);
 send_key(INPUT_ACTION_REPEAT,INPUT_BTN_RIGHT);send_key(INPUT_ACTION_RELEASE,INPUT_BTN_RIGHT);
 assert(next_drive.duty_permille==890&&adjustments==count+5);
 assert(s_drive.duty_permille==890&&s_waiting_for_setting);
 // Window four was already in flight when the equal-valued request arrived.
 fixture_status.adjustment_window=5;
 tick(s_timer);change_tuning(TUNE_STEP,1);assert(s_waiting_for_setting);
 fixture_status.field.windows=4;tick(s_timer);settle();
 assert(s_waiting_for_setting&&has_text(s_screen,"Pending"));
 fixture_status.field.windows=5;tick(s_timer);assert(!s_waiting_for_setting);
 change_tuning(TUNE_FREQUENCY,-1);
 assert(s_waiting_for_setting&&fixture_status.adjustment_window==6);
 unsigned stopped=stops;key(INPUT_BTN_BACK);
 assert(stops==stopped+1&&s_view==RFID_VIEW_JOB&&s_is_job_active);
 fixture_status.cleanup_error=ESP_FAIL;tick(s_timer);assert(has_text(s_screen,"Cleanup"));
 key(INPUT_BTN_OK);assert(stops==stopped+2);
 fixture_status.cleanup_error=0;fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;
 tick(s_timer);settle();assert(has_text(s_screen,"not sampled"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-tune-cancel-last",wide,palette);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_TUNE);
 s_drive.frequency_hz=139500;paint_tuning();
 choose(TUNE_ACTION);assert(s_view==RFID_VIEW_TUNING);
 fixture_status.field=(rfid_service_field_t){.drive=last_request.drive,.windows=150,.data_edges=42,
    .timer={139616,891},.measured_hz=139490,.has_carrier=true};
 strcpy(fixture_status.report,"Carrier tuning\nSamples  150\nIn band  150\nLast window  100 ms\nField  Present\nMeasured  139490 Hz\nData edges  42\nTarget  139500 Hz\nTimer  139616 Hz\nDuty set  89.0%\nTimer duty  89.1%\nCarrier stopped");
 complete(false);assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Completed"));
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"Carrier stopped"));
 assert(has_text(s_screen,"Timer duty")&&has_text(s_screen,"89.1%"));
 menu_component_select(&s_menu,11);settle();snapshot("rfid-tune-report",wide,palette);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_TUNE);
 choose(TUNE_ACTION);assert(!s_status.adjustment_window&&s_waiting_for_setting);
 fixture_status.stage=RFID_STAGE_READING;
 fixture_status.field=(rfid_service_field_t){.windows=149,.drive=last_request.drive,.has_carrier=true,.timer={139616,891},.measured_hz=139490};
 tick(s_timer);assert(!s_waiting_for_setting);
 change_tuning(TUNE_FREQUENCY,1);
 fixture_status.adjustment_window=150;
 strcpy(fixture_status.report,"Carrier tuning\nSamples  149\nCarrier stopped\nLast adjustment not sampled");
 complete(false);settle();
 assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Completed")&&has_text(s_screen,"not sampled"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-tune-end-last",wide,palette);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"not sampled"));
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_TUNE);
 choose(TUNE_ACTION);choose(TUNE_ACTION);assert(s_view==RFID_VIEW_JOB&&fixture_status.stage==RFID_STAGE_STOPPING);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;
 tick(s_timer);assert(has_text(s_screen,"Failed"));key(INPUT_BTN_OK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_TUNE);
 for(unsigned tuning=0;tuning<2;tuning++){
  unsigned before=requests;
  choose(tuning?EXTRA_TUNE:EXTRA_FIELD);
  if(tuning)choose(TUNE_ACTION);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=LF_RFID_ERR_OUTPUT_HIGH;tick(s_timer);settle();
  assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"LF output high"));
  assert(has_text(s_screen,"Check GPIO2 and GPIO11")&&!has_text(s_screen,"Name already in use"));
  inside(s_job_detail,lv_obj_get_parent(s_job_detail));
  snapshot(tuning?"rfid-tune-high":"rfid-field-high",wide,palette);
  key(INPUT_BTN_BACK);
  if(tuning){assert(s_view==RFID_VIEW_TUNE);key(INPUT_BTN_BACK);}
  assert(s_view==RFID_VIEW_EXTRA&&requests==before+1);
  unsigned prior_stops=stops;
  choose(tuning?EXTRA_TUNE:EXTRA_FIELD);
  if(tuning)choose(TUNE_ACTION);
  fixture_status.stage=RFID_STAGE_READING;
  fixture_status.field=(rfid_service_field_t){.drive=last_request.drive,.windows=1,.has_carrier=true,
     .measured_hz=tuning?139490:79999,.timer={0,0}};
  tick(s_timer);settle();
  assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"No valid report")&&!s_is_job_active);
  assert(stops==prior_stops+1&&!fixture_status.ticket&&!s_is_return_pending);
  key(INPUT_BTN_BACK);
  if(tuning){assert(s_view==RFID_VIEW_TUNE);key(INPUT_BTN_BACK);}
  assert(s_view==RFID_VIEW_EXTRA&&requests==before+2);
  // The detached worker still owns the hardware until its cleanup finishes.
  assert(fixture_status.active);
  choose(EXTRA_FIELD);
  assert(s_view==RFID_VIEW_EXTRA&&requests==before+2&&!strcmp(notice,"RFID busy"));
  fixture_status.active=false;
 }
}
static void check_extended(lv_obj_t *root,const char *name){
 lv_obj_t *label=find_label(root,name);
 assert(label);
 const lv_font_t *font=lv_obj_get_style_text_font(label,0);
 for(size_t i=0;i<sizeof(extended)/sizeof(*extended);++i){
  lv_font_glyph_dsc_t glyph;
  assert(lv_font_get_glyph_dsc(font,&glyph,extended[i],0)&&!glyph.is_placeholder&&glyph.adv_w);
  assert(glyph.box_h+glyph.ofs_y<=font->line_height-font->base_line);
  assert(glyph.ofs_y>=-font->base_line);
 }
}

static void check_file_names(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(1);
 const char *names[]={"Cafè.rfid","Café.rfid","Curaçao.rfid","Åland.rfid"};
 fixture_status.files.count=4;
 for(unsigned i=0;i<4;++i)strcpy(fixture_status.files.names[i],names[i]);
 complete(false);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_FILES);
 snapshot("rfid-accents",wide,palette);
 for(unsigned i=0;i<4;++i)check_extended(s_menu.items[i],names[i]);
 choose(1);assert(!strcmp(last_request.name,names[1]));
 complete_load();
 check_extended(s_menu.items[0],names[1]);
 choose(RECORD_EDIT_INDEX);enter_text("0000000000");
 check_extended(panel,names[1]);assert(has_text(panel,"Replace saved data?\nCafé.rfid\nEM-Micro EM4100"));answer(false);
 choose(RECORD_DELETE_INDEX);check_extended(panel,names[1]);
 assert(has_text(panel,"Delete saved file?\nCafé.rfid\nEM-Micro EM4100\n01 02 03 04 05"));
 assert(!btn_confirms[btn_sel]);
 snapshot("rfid-accents-delete",wide,palette);answer(false);
 choose(RECORD_FILE_OR_RETRY_INDEX);
 assert(keyboard_is_open()&&!strcmp(lv_textarea_get_text(s_text),"Café"));
 check_extended(s_text,"Café");
 snapshot("rfid-accents-rename",wide,palette);
 enter_text("Café 2");
 assert(!strcmp(last_request.name,names[1])&&!strcmp(last_request.destination,"Café 2.rfid"));
 complete(false);key(INPUT_BTN_OK);check_extended(s_menu.items[0],"Café 2.rfid");
 char full[RFID_FILE_NAME_SIZE]="";
 for(unsigned i=0;i<29;++i)strcat(full,"Æ");
 strcat(full,".rfid");
 assert(strlen(full)==RFID_FILE_NAME_SIZE-1);
 strcpy(s_name,full);build_view(RFID_VIEW_RECORD);
 choose(RECORD_DELETE_INDEX);check_extended(panel,full);
 snapshot("rfid-accents-max",wide,palette);
 inside(find_label(panel,full),panel);answer(false);
 memset(full,'W',56);strcpy(full+56,"é.rfid");
 strcpy(s_name,full);
 key(INPUT_BTN_BACK);assert(last_request.operation==RFID_OPERATION_LOCATE);
 assert(!strcmp(last_request.name,full));
 fixture_status.files.count=2;fixture_status.files.position=1;
 strcpy(fixture_status.files.names[0],"A.rfid");
 strcpy(fixture_status.files.names[1],full);
 complete(false);assert(s_view==RFID_VIEW_FILES);
 assert(s_menu.selected==1);check_extended(s_menu.items[1],full);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_report_row(int index,const char *expected){
 assert(s_view==RFID_VIEW_REPORT&&s_menu.selected==index&&index<s_menu.item_count);
 lv_obj_t *item=s_menu.items[index];
 lv_obj_t *label=lv_obj_get_child_by_type(item,0,&lv_label_class);
 assert(label&&!strcmp(lv_label_get_text(label),expected));
 assert(lv_label_get_long_mode(label)==LV_LABEL_LONG_SCROLL_CIRCULAR);
 inside(item,s_menu.items_cont);
 inside(label,item);
}
static void check_catalog_reports(void){
 ui_rfid_menu_open();choose(2);
 for(unsigned id=0;id<RFID_PROTOCOL_COUNT;id++){
  if(id){
    menu_component_select(&s_menu,0);
    key(INPUT_BTN_RIGHT);
    assert(msgbox_is_open());answer(true);
  }
  const rfid_protocol_info_t *info=rfid_protocol_info(id);
  assert(s_view==RFID_VIEW_MANUAL&&s_record.protocol==id&&s_record.length==info->data_size);
  assert(!s_hex[0]&&has_text(s_menu.items[0],info->name));
  choose(MANUAL_LAYOUT_INDEX);
  assert(last_request.operation==RFID_OPERATION_LAYOUT&&last_request.protocol==id&&!last_request.record.length);
  complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT);
  key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_MANUAL&&s_menu.selected==MANUAL_LAYOUT_INDEX&&!s_hex[0]);
  char hex[HEX_SIZE]={0};
  memset(hex,'0',info->data_size*HEX_PER_BYTE);
  choose(1);enter_text(hex);
  choose(2);assert(s_view==RFID_VIEW_RECORD&&!s_has_file);
  char brief[RFID_PROTOCOL_BRIEF_SIZE];
  assert(!rfid_protocol_display_summary(&s_record,brief,sizeof(brief)));
  if(id==RFID_PROTOCOL_FDX_B)assert(!strcmp(brief,"000-000000000000 No ISO Unavailable"));
  menu_component_select(&s_menu,RECORD_INFO_INDEX);settle();
  lv_obj_t *summary=lv_obj_get_child_by_type(s_menu.items[RECORD_INFO_INDEX],0,&lv_label_class);
  assert(summary&&strstr(lv_label_get_text(summary),brief));
  assert(lv_label_get_long_mode(summary)==LV_LABEL_LONG_SCROLL_CIRCULAR);
  inside(summary,s_menu.items[RECORD_INFO_INDEX]);
  for(int action=RECORD_INFO_INDEX;action<=RECORD_LAYOUT_INDEX;action++){
    choose(action);
    assert(s_view==RFID_VIEW_JOB&&last_request.operation==(action==RECORD_INFO_INDEX?RFID_OPERATION_INFO:RFID_OPERATION_LAYOUT));
    assert(last_request.protocol==id);
    rfid_protocol_record_t record={.protocol=id,.length=info->data_size};
    if(action==RECORD_INFO_INDEX)assert(last_request.record.protocol==id&&last_request.record.length==record.length&&!memcmp(last_request.record.data,record.data,record.length));
    else assert(!last_request.record.length&&!last_request.timeout_ms);
    char expected[RFID_PROTOCOL_REPORT_SIZE];
    if(action==RECORD_INFO_INDEX)assert(rfid_protocol_describe(&record,expected,sizeof(expected))==ESP_OK);
    else assert(rfid_protocol_describe_layout(id,expected,sizeof(expected))==ESP_OK);
    complete(false);key(INPUT_BTN_OK);
    assert(!strcmp(s_status.report,expected));
    int index=0;
    for(char *line=expected;line;){
      char *end=strchr(line,'\n');
      if(end)*end++='\0';
      if(index)key(INPUT_BTN_DOWN);
      check_report_row(index++,line);
      line=end;
    }
    assert(index==s_menu.item_count);
    key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD&&s_menu.selected==action);
  }
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_MANUAL&&s_record.protocol==id&&!strcmp(s_hex,hex));
 }
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_read_result(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(0);choose(1);
 assert(s_view==RFID_VIEW_JOB&&fixture_status.active);
 fixture_status.stage=RFID_STAGE_READING;
 fixture_status.pulses=256;fixture_status.read_flags=RFID_READ_ASK|RFID_READ_AUTO;
 fixture_status.read_activity=(rfid_service_read_activity_t){.ask_starts=1,.last_mode=RFID_READ_ASK,.signal_starts=1,
   .event_count=3,.events={1,3,4}};
 tick(s_timer);settle();assert(has_text(s_screen,"Listening")&&has_text(s_screen,"Pulses 256"));
 assert(has_text(s_screen,"Signals 1")&&!s_retry_button.obj);
 unsigned before=requests;
 key(INPUT_BTN_LEFT);key(INPUT_BTN_RIGHT);assert(!msgbox_is_open()&&requests==before);
 key(INPUT_BTN_UP);assert(has_text(s_screen,"Event 3 / 3")&&has_text(s_screen,"Signal ended"));
 key(INPUT_BTN_UP);assert(has_text(s_screen,"Event 2 / 3")&&has_text(s_screen,"Signal detected"));
 assert(lv_obj_has_flag(test_card,LV_OBJ_FLAG_CLICKABLE));
 lv_obj_send_event(test_card,LV_EVENT_CLICKED,NULL);settle();
 assert(has_text(s_screen,"Event 1 / 3")&&has_text(s_screen,"ASK started"));
 key(INPUT_BTN_UP);assert(!s_event_number&&has_text(s_screen,"Listening"));
 key(INPUT_BTN_DOWN);assert(s_event_number==1);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_TIMEOUT;
 fixture_status.read_flags=0;tick(s_timer);settle();
 assert(has_text(s_screen,"Read timed out")&&!s_retry_button.obj);
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-read-timeout",wide,palette);
 assert(!s_event_number);key(INPUT_BTN_UP);assert(s_event_number==3&&has_text(s_screen,"Signal ended"));
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_READ);
 choose(1);before=requests;
 fixture_status.read_activity=(rfid_service_read_activity_t){.ask_starts=1,.psk_starts=1,
    .candidate_starts=1,.signal_starts=2,.last_mode=RFID_READ_PSK,.event_count=6,.events={1,3,4,2,3,5}};
 fixture_status.stage=RFID_STAGE_READING;fixture_status.pulses=512;
 fixture_status.read_flags=RFID_READ_PSK|RFID_READ_AUTO|RFID_READ_SIGNAL|RFID_READ_CANDIDATE;
 tick(s_timer);unsigned prior_stops=stops;
 key(INPUT_BTN_UP);assert(s_event_number==6&&has_text(s_screen,"Confirming"));
 fixture_status.read_activity.event_count=14;
 memcpy(fixture_status.read_activity.events,(uint8_t[]){4,3,4,3,4,3,4,3},8);
 fixture_status.read_activity.signal_starts=6;
 tick(s_timer);settle();assert(!s_event_number&&has_text(s_screen,"Signals 6"));
 key(INPUT_BTN_DOWN);assert(s_event_number==7&&has_text(s_screen,"Signal ended"));
 snapshot("rfid-live-event",wide,palette);
 key(INPUT_BTN_BACK);
 assert(stops==prior_stops+1&&s_is_job_active);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;fixture_status.read_flags=0;
 fixture_status.read_activity.event_count=16;
 memcpy(fixture_status.read_activity.events,(uint8_t[]){4,3,4,3,4,3,6,4},8);
 tick(s_timer);settle();
 assert(!s_event_number&&has_text(s_screen,"Operation stopped")&&has_text(s_screen,"Signals 6")&&has_text(s_screen,"Candidates 1"));
 assert(!s_retry_button.obj&&!is_read_result()&&requests==before);
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-read-cancel",wide,palette);
 key(INPUT_BTN_UP);key(INPUT_BTN_UP);assert(s_event_number==15&&has_text(s_screen,"Confirmation ended"));
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_READ);
 choose(1);before=requests;
 fixture_status.read_activity=(rfid_service_read_activity_t){.ask_starts=2,.psk_starts=1,.candidate_starts=1,
  .signal_starts=3,.last_mode=RFID_READ_ASK,.event_count=12,.events={1,3,4,3,5,6,4,7}};
 complete(true);settle();
 assert(is_read_result()&&s_retry_button.obj&&!s_is_job_active&&requests==before);
 assert(has_text(s_screen,"Read complete")&&has_text(s_screen,"EM-Micro EM4100")&&has_text(s_screen,"5 bytes"));
 assert(has_text(s_screen,"Retry")&&has_text(s_screen,"More")&&has_text(s_screen,"Candidates 1"));
 assert(has_text(s_screen,"Variant  EM4100/64")&&!has_text(s_screen,"0102030405"));
 inside(s_job_title,lv_obj_get_parent(s_job_title));inside(s_job_protocol,lv_obj_get_parent(s_job_protocol));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));inside(s_job_button.obj,s_screen);inside(s_retry_button.obj,s_screen);
 lv_area_t a,b;lv_obj_get_coords(s_retry_button.obj,&a);lv_obj_get_coords(s_job_button.obj,&b);
 assert(a.x2<b.x1);
 snapshot("rfid-read-result",wide,palette);
 lv_obj_t *button=s_retry_button.obj;
 key(INPUT_BTN_UP);assert(has_text(s_screen,"Event 12 / 12")&&has_text(s_job_detail,"Read complete"));
 for(unsigned i=11;i>=5;i--){
  key(INPUT_BTN_UP);assert(s_event_number==i&&s_retry_button.obj==button&&requests==before);
  inside(s_job_detail,lv_obj_get_parent(s_job_detail));
  assert(has_text(s_job_detail,rfid_service_event_label(s_read_summary.events[i-5])));
  if(i==10)snapshot("rfid-review-event",wide,palette);
 }
 key(INPUT_BTN_UP);assert(!s_event_number&&has_text(s_screen,"Candidates 1"));
 key(INPUT_BTN_DOWN);assert(s_event_number==5);
 key(INPUT_BTN_UP);assert(!s_event_number&&s_retry_button.obj==button);
 assert(!strcmp(rfid_service_event_label(99),"Unknown"));
 rfid_protocol_record_t saved=s_record;
 rfid_service_read_activity_t old_activity=s_read_summary;
 s_read_summary=(rfid_service_read_activity_t){.ask_starts=30,.psk_starts=30,.candidate_starts=60,
      .signal_starts=33554431,.last_mode=RFID_READ_PSK};
 s_record=(rfid_protocol_record_t){.protocol=RFID_PROTOCOL_FDX_B,.length=11,
     .data={0,0,0,0,3,0xff,0x80,0,0xff,0x80}};
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,wide?"1023-000000000000 No ISO 51.67C/125.00F":
                               "1023-000000000000\nNo ISO 51.67C/125.00F"));
 assert(has_text(s_screen,"Candidates 60"));
 inside(s_job_title,lv_obj_get_parent(s_job_title));inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-non-animal-summary",wide,palette);
 s_record.data[7]=1;
 memset(s_record.data,0xff,6);
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,wide?"1023-274877906943 No ISO 51.67C/125.00F":
                               "1023-274877906943\nNo ISO 51.67C/125.00F"));
 assert(has_text(s_screen,"Candidates 60"));
 inside(s_job_title,lv_obj_get_parent(s_job_title));inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-animal-summary",wide,palette);
 s_record.data[6]=0;
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,wide?"1023-274877906943 N/A 51.67C/125.00F?":
                               "1023-274877906943\nN/A 51.67C/125.00F?"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));
 snapshot("rfid-animal-unmarked",wide,palette);
 s_record.data[6]=0x80;
 memset(s_record.data,0,6);
 s_record.data[0]=0x80;s_record.data[5]=0xc8;s_record.data[8]=0x80;s_record.data[9]=0;
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,wide?"076-000000000001 BR/BRA 23.44C/74.20F":
                               "076-000000000001\nBR/BRA 23.44C/74.20F"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));snapshot("rfid-animal-brazil",wide,palette);
 s_record=(rfid_protocol_record_t){.protocol=RFID_PROTOCOL_FDX_A,.length=5,
     .data={0x80,1,2,4,8}};
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,"ID 0001020408  Odd parity OK"));
 s_record.data[0]=0;
 build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,"ID 0001020408  Odd parity Invalid"));
 inside(s_job_detail,lv_obj_get_parent(s_job_detail));snapshot("rfid-animal-parity",wide,palette);
 s_record.length=0;build_view(RFID_VIEW_RESULT);settle();
 assert(has_text(s_screen,"Description unavailable")&&has_text(s_screen,"More"));
 s_record=saved;s_read_summary=old_activity;build_view(RFID_VIEW_RESULT);settle();
 assert(requests==before);
 key(INPUT_BTN_RIGHT);choose(RECORD_INFO_INDEX);complete(false);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_REPORT);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD);
 key(INPUT_BTN_BACK);assert(is_read_result()&&has_text(s_screen,"Signals 3"));
 assert(has_text(s_screen,"Candidates 1")&&s_status.operation==RFID_OPERATION_INFO);
 key(INPUT_BTN_UP);assert(s_event_number==12&&has_text(s_screen,"Event 12 / 12"));
 key(INPUT_BTN_DOWN);assert(!s_event_number&&has_text(s_screen,"Candidates 1"));
 assert(requests==before+1);before=requests;
 lv_obj_t *retry=s_retry_button.obj;tick(s_timer);assert(retry==s_retry_button.obj);
 lv_obj_send_event(retry,LV_EVENT_CLICKED,NULL);answer(false);assert(is_read_result()&&requests==before);
 key(INPUT_BTN_BACK);answer(false);assert(is_read_result()&&s_record.data[0]==1&&requests==before);
 key(INPUT_BTN_LEFT);reject_request=true;answer(true);reject_request=false;
 assert(is_read_result()&&requests==before&&s_record.data[0]==1);
 key(INPUT_BTN_LEFT);answer(true);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_READ&&last_request.protocol==RFID_PROTOCOL_AUTO);
 assert(s_is_job_active&&!s_retry_button.obj&&!s_record.data[0]&&!s_status.has_record);
 assert(s_ticket&&s_ticket==fixture_status.ticket);
 fail_retry=true;complete(true);fail_retry=false;settle();
 assert(is_read_result()&&!s_retry_button.obj&&strstr(notice,"Press Left"));
 key(INPUT_BTN_LEFT);answer(false);assert(is_read_result());
 lv_obj_send_event(s_job_button.obj,LV_EVENT_CLICKED,NULL);settle();
 assert(s_view==RFID_VIEW_RECORD&&s_record.data[0]==1);
 assert(s_hex[0]&&s_ticket&&s_status.has_record);
 before=requests;
 choose(RECORD_EDIT_INDEX);enter_text("0A02030405");key(INPUT_BTN_BACK);
 assert(is_read_result()&&!msgbox_is_open()&&has_text(s_screen,"Edited record"));
 assert(s_record.data[0]==10&&requests==before);
 snapshot("rfid-edited-summary",wide,palette);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_RECORD&&!strcmp(s_hex,"0A02030405"));
 choose(4);enter_text("Conflict");fixture_status.active=false;
 fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=RFID_FILE_ERR_NAME_IN_USE;
 tick(s_timer);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD);
 key(INPUT_BTN_BACK);assert(is_read_result()&&!msgbox_is_open());
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_RECORD&&!keyboard_is_open()&&requests==before+1);
 key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);assert(msgbox_is_open());answer(true);
 assert(s_view==RFID_VIEW_HOME&&s_menu.selected==0&&!s_is_edited&&!s_read_summary.ask_starts);
 assert(!s_ticket&&!fixture_status.ticket&&!s_status.has_record&&!s_status.record.data[0]);
 for(size_t i=0;i<sizeof(s_hex);i++)assert(!s_hex[i]);
 choose(0);menu_component_select(&s_menu,0);key(INPUT_BTN_RIGHT);choose(1);complete(true);key(INPUT_BTN_LEFT);answer(true);
 assert(last_request.protocol==RFID_PROTOCOL_EM4100&&s_is_job_active);
 complete(true);key(INPUT_BTN_BACK);answer(true);assert(!s_record.data[0]&&s_view==RFID_VIEW_HOME);
 assert(!s_ticket&&!fixture_status.ticket&&!s_status.has_record&&s_read_protocol==RFID_PROTOCOL_AUTO);
 choose(0);choose(1);complete(true);key(INPUT_BTN_RIGHT);assert(s_hex[0]&&s_record.data[0]);
 s_pending_record=s_record;
 ui_rfid_menu_stop();
 assert(!s_hex[0]&&!s_record.data[0]&&!s_status.record.data[0]&&!s_pending_record.length);
 assert(!fixture_status.ticket&&!s_ticket);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
 ui_rfid_menu_open();choose(0);fail_event_touch=true;choose(1);fail_event_touch=false;
 assert(strstr(notice,"Press Up for events"));
 fixture_status.read_activity=(rfid_service_read_activity_t){.event_count=4,.events={1,5,6,7}};
 complete(true);key(INPUT_BTN_UP);assert(has_text(s_screen,"Event 4 / 4"));key(INPUT_BTN_OK);
 fail_card=true;key(INPUT_BTN_BACK);fail_card=false;
 assert(!s_is_open&&!s_timer&&!s_ticket&&!fixture_status.ticket&&!s_hex[0]&&!s_record.data[0]);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_protocol_picker(unsigned wide,unsigned palette){
 unsigned before=requests;
 ui_rfid_menu_open();choose(2);choose(0);
 assert(s_view==RFID_VIEW_PROTOCOLS&&s_picker_origin==RFID_VIEW_MANUAL);
 for(int page=0;page<2;page++){
  if(page)choose(s_menu.item_count-1);
  assert(s_view==RFID_VIEW_PROTOCOLS&&s_menu.item_count==14&&s_menu.selected==0);
  assert(has_text(s_screen,page?"Previous page":"Next page")&&!has_text(s_screen,"Automatic ASK / PSK"));
  for(int index=0;index<13;index++){
   int protocol=page*13+index;
   char label[RFID_PROTOCOL_LABEL_SIZE];
   assert(!rfid_protocol_label(protocol,label,sizeof(label)));
   if(index)key(INPUT_BTN_DOWN);
   assert(s_menu.selected==index&&has_text(s_menu.items[index],label));
   inside(s_menu.items[index],s_menu.items_cont);
   if(index==12)snapshot(page?"rfid-picker-end":"rfid-picker-middle",wide,palette);
  }
 }
 lv_obj_send_event(s_menu.items[12],LV_EVENT_CLICKED,NULL);settle();
 assert(s_view==RFID_VIEW_MANUAL&&s_record.protocol==RFID_PROTOCOL_INSTA_FOB&&!s_hex[0]);
 choose(0);assert(s_view==RFID_VIEW_PROTOCOLS&&s_menu.selected==12&&s_protocol_start==13);
 key(INPUT_BTN_RIGHT);assert(s_menu.selected==12);choose(13);
 assert(!s_protocol_start&&s_menu.selected==0);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_MANUAL&&s_record.protocol==RFID_PROTOCOL_INSTA_FOB);
 key(INPUT_BTN_RIGHT);assert(s_record.protocol==RFID_PROTOCOL_EM4100);
 choose(1);enter_text("AABBCCDDEE");choose(0);choose(0);
 assert(!msgbox_is_open()&&s_view==RFID_VIEW_MANUAL&&!strcmp(s_hex,"AABBCCDDEE"));
 choose(0);choose(1);assert(msgbox_is_open()&&has_text(panel,"clears the entered data"));
 snapshot("rfid-protocol-discard",wide,palette);answer(false);
 assert(s_view==RFID_VIEW_PROTOCOLS&&s_menu.selected==1&&s_record.data[0]==0xAA);
 key(INPUT_BTN_BACK);assert(!strcmp(s_hex,"AABBCCDDEE"));
 key(INPUT_BTN_LEFT);answer(false);assert(s_view==RFID_VIEW_MANUAL&&s_record.data[0]==0xAA);
 choose(0);key(INPUT_BTN_RIGHT);choose(12);answer(true);
 assert(s_view==RFID_VIEW_MANUAL&&!s_hex[0]&&!s_record.data[0]&&s_record.protocol==RFID_PROTOCOL_INSTA_FOB);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
 choose(0);choose(0);
 assert(s_view==RFID_VIEW_PROTOCOLS&&!s_protocol_start&&s_menu.item_count==15);
 assert(has_text(s_menu.items[0],"Automatic ASK / PSK"));
 snapshot("rfid-picker-read",wide,palette);
 choose(13);assert(s_view==RFID_VIEW_READ&&s_read_protocol==12);
 choose(0);assert(s_menu.selected==13);
 key(INPUT_BTN_RIGHT);assert(s_protocol_start==13&&s_menu.item_count==14);
 key(INPUT_BTN_LEFT);assert(!s_protocol_start&&s_menu.selected==13);
 choose(0);assert(s_read_protocol==RFID_PROTOCOL_AUTO);
 choose(0);key(INPUT_BTN_RIGHT);choose(12);assert(s_read_protocol==RFID_PROTOCOL_INSTA_FOB);
 assert(requests==before&&!s_ticket&&!s_is_job_active);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME&&s_read_protocol==RFID_PROTOCOL_AUTO);
 choose(2);assert(s_record.protocol==RFID_PROTOCOL_INSTA_FOB);
 key(INPUT_BTN_RIGHT);choose(1);enter_text("0102030405");choose(0);choose(1);
 assert(msgbox_is_open());ui_rfid_menu_stop();assert(!msgbox_is_open()&&!s_timer);
 ui_rfid_menu_open();choose(2);protocol_confirm(true);
 assert(s_view==RFID_VIEW_MANUAL&&!s_hex[0]&&s_record.protocol==RFID_PROTOCOL_EM4100);
 fail_row=true;choose(0);fail_row=false;
 assert(!s_is_open&&!s_timer&&requests==before);key(INPUT_BTN_BACK);assert(destination==SCREEN_MENU);
 if(s_screen)lv_obj_delete(s_screen);
 ui_rfid_menu_open();choose(1);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Record.rfid");
 complete(false);key(INPUT_BTN_OK);
 key(INPUT_BTN_RIGHT);assert(s_view==RFID_VIEW_PATH&&s_path_origin==RFID_VIEW_FILES);
 reject_request=true;choose(PATH_INFO);reject_request=false;
 assert(s_view==RFID_VIEW_PATH&&!s_has_file);
 choose(PATH_INFO);
 assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_FILE_INFO);
 assert(!strcmp(last_request.name,"Record.rfid")&&!*last_request.folder&&!last_request.record.length);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=ESP_ERR_NOT_FOUND;tick(s_timer);
 assert(has_text(s_screen,"File not found"));key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_PATH);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_FILES&&!s_has_file&&!s_hex[0]);
 choose(0);complete_load();
 assert(s_hex[0]&&s_status.has_record&&s_has_file);
 key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_HOME&&!s_ticket&&!fixture_status.ticket&&!s_status.has_record);
 assert(!s_hex[0]&&!s_has_file&&!s_record.data[0]&&!s_name[0]&&!s_pending_name[0]);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_name_conflict(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(2);choose(1);enter_text("0102030405");choose(2);
 for(unsigned rename=0;rename<2;rename++){
  int action=rename?RECORD_FILE_OR_RETRY_INDEX:4;
  choose(action);enter_text("Café");
  assert(last_request.operation==(rename?RFID_OPERATION_RENAME:RFID_OPERATION_SAVE));
  unsigned before=requests;
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=ESP_ERR_NOT_ALLOWED;tick(s_timer);lv_tick_inc(2000);tick(s_timer);
  assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Name already in use"));
  assert(has_text(s_screen,"Edit name")&&requests==before&&s_has_file==!!rename);
  if(!rename)snapshot("rfid-name-conflict",wide,palette);
  if(rename){
   assert(!strcmp(s_name,"First.rfid"));
   lv_obj_send_event(s_job_button.obj,LV_EVENT_CLICKED,NULL);settle();
  }else key(INPUT_BTN_OK);
  assert(keyboard_is_open()&&!strcmp(lv_textarea_get_text(s_text),"Café")&&requests==before);
  check_extended(s_text,"Café");
  const char *stem=rename?"Second":"First";
  enter_text(stem);assert(requests==before+1);
  assert(last_request.operation==(rename?RFID_OPERATION_RENAME:RFID_OPERATION_SAVE));
  if(rename)assert(!strcmp(last_request.name,"First.rfid")&&!strcmp(last_request.destination,"Second.rfid"));
  else assert(!strcmp(last_request.name,"First.rfid")&&last_request.record.data[0]==1);
  complete(false);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_RECORD&&s_has_file&&!strcmp(s_name,rename?"Second.rfid":"First.rfid"));
 }
 for(unsigned fault=0;fault<3;fault++){
  choose(4);enter_text("Third");unsigned before=requests;
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=fault==0?ESP_ERR_NOT_ALLOWED:fault==1?ESP_ERR_INVALID_STATE:ESP_FAIL;
  tick(s_timer);assert(has_text(s_screen,fault?"Check microSD":"Name already in use"));
  key(fault?INPUT_BTN_OK:INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_RECORD&&!keyboard_is_open()&&requests==before);
  assert(s_has_file&&!strcmp(s_name,"Second.rfid")&&s_record.data[0]==1);
 }
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_success_return(unsigned wide,unsigned palette){
 assert(SUCCESS_RETURN_MS==1500);
 ui_rfid_menu_open();choose(2);choose(1);enter_text("0102030405");choose(2);
 assert(s_view==RFID_VIEW_RECORD&&!s_has_file);
 choose(3);choose(0);answer(true);
 fixture_status.write_submitted=true;complete(true);
 unsigned before=requests;
 lv_tick_inc(1499);tick(s_timer);assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Targets"));
 lv_tick_inc(1);tick(s_timer);
 assert(s_view==RFID_VIEW_RECORD&&!s_has_file&&requests==before);
 choose(4);enter_text("Sample");before=requests;
 fixture_status.stage=RFID_STAGE_STOPPING;fixture_status.cleanup_error=ESP_FAIL;
 lv_tick_inc(2000);tick(s_timer);
 assert(s_view==RFID_VIEW_JOB&&s_is_job_active&&!s_has_file&&requests==before);
 fixture_status.cleanup_error=0;complete(false);
 assert(s_has_file&&has_text(s_screen,"File saved")&&has_text(s_screen,"Review"));
 snapshot("rfid-save-success",wide,palette);
 lv_tick_inc(1499);tick(s_timer);
 assert(s_view==RFID_VIEW_JOB&&requests==before);
 is_input_locked=true;lv_tick_inc(1);tick(s_timer);assert(requests==before);
 is_input_locked=false;tick(NULL);assert(requests==before);
 tick(s_timer);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_LOCATE&&last_request.include_folders);
 assert(!strcmp(last_request.name,"Sample.rfid")&&!*last_request.folder);
 lv_tick_inc(2000);tick(s_timer);assert(requests==before+1&&s_is_job_active);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Sample.rfid");
 complete(false);assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Sample.rfid"));
 assert(s_selection[RFID_VIEW_HOME]==HOME_SAVED_INDEX);
 choose(0);complete_load();
 choose(RECORD_FILE_OR_RETRY_INDEX);enter_text("Renamed");complete(false);
 before=requests;key(INPUT_BTN_BACK);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_LOCATE);
 assert(!strcmp(last_request.name,"Renamed.rfid")&&last_request.include_folders);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;
 tick(s_timer);lv_tick_inc(2000);tick(s_timer);
 assert(requests==before+1&&s_view==RFID_VIEW_JOB&&has_text(s_screen,"Failed"));
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Library changed"));
 key(INPUT_BTN_OK);fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Renamed.rfid");
 complete(false);assert(s_view==RFID_VIEW_JOB);key(INPUT_BTN_OK);
 choose(0);complete_load();
 choose(RECORD_EDIT_INDEX);enter_text("0102030405");answer(true);complete(false);
 before=requests;lv_tick_inc(1500);tick(s_timer);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_LOCATE);
 assert(!strcmp(last_request.name,"Renamed.rfid")&&last_request.include_folders);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Renamed.rfid");
 complete(false);assert(s_view==RFID_VIEW_FILES);
 choose(0);complete_load();choose(3);choose(0);answer(true);
 fixture_status.write_submitted=true;complete(true);before=requests;
 lv_tick_inc(1500);tick(s_timer);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_LOCATE);
 assert(last_request.include_folders&&!strcmp(last_request.name,"Renamed.rfid")&&s_requires_file);
 fixture_status.files.count=RFID_FILE_PAGE_SIZE;fixture_status.files.position=7;
 for(unsigned i=0;i<7;i++)snprintf(fixture_status.files.names[i],64,"Earlier_%u.rfid",i);
 strcpy(fixture_status.files.names[7],"Renamed.rfid");
 fixture_status.files.has_more=true;complete(false);
 assert(s_view==RFID_VIEW_FILES&&s_menu.selected==7&&requests==before+1);
 choose(8);assert(last_request.operation==RFID_OPERATION_LIST&&!strcmp(last_request.name,"Renamed.rfid"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Z.rfid");
 complete(false);key(INPUT_BTN_OK);assert(s_page==1);
 choose(0);complete_load();choose(RECORD_DELETE_INDEX);answer(true);
 complete(false);assert(has_text(s_screen,"open")&&has_text(s_screen,"files"));
 snapshot("rfid-delete-success",wide,palette);before=requests;
 lv_tick_inc(1500);tick(s_timer);
 assert(requests==before+1&&last_request.operation==RFID_OPERATION_LIST&&!*last_request.name);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Renamed.rfid");
 complete(false);assert(s_view==RFID_VIEW_FILES&&!s_page&&!s_cursors);
 choose(0);complete_load();
 choose(RECORD_FILE_OR_RETRY_INDEX);enter_text("Again");complete(false);before=requests;
 ui_rfid_menu_stop();ui_rfid_menu_open();lv_tick_inc(2000);tick(s_timer);
 assert(requests==before&&s_view==RFID_VIEW_HOME);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
 destination=-1;
 assert(ui_rfid_menu_open_file("Lab","Again.rfid",false));
 complete_load();choose(RECORD_FILE_OR_RETRY_INDEX);enter_text("Lab2");
 complete(false);before=requests;lv_tick_inc(1500);tick(s_timer);
 assert(destination==SCREEN_FILES&&!s_is_open&&!s_timer&&requests==before);
 lv_obj_delete(s_screen);
}
static void check_folders(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(1);
 assert(last_request.include_folders&&!*last_request.folder);
 fixture_status.files.count=2;
 strcpy(fixture_status.files.names[0],"Box");fixture_status.files.is_folder[0]=true;
 strcpy(fixture_status.files.names[1],"File.rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(has_text(s_menu.items[0],"Folder"));
 choose(0);assert(!strcmp(last_request.folder,"Box")&&!*s_folder);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=ESP_ERR_NOT_FOUND;tick(s_timer);assert(has_text(s_screen,"Folder not found"));key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_FILES&&!*s_folder&&s_files.count==2);
 choose(0);fixture_status.files.count=2;fixture_status.files.has_more=true;
 strcpy(fixture_status.files.names[0],"Café");fixture_status.files.is_folder[0]=true;
 strcpy(fixture_status.files.names[1],"Test.rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(!strcmp(s_folder,"Box")&&s_menu.item_count==7);
 assert(has_text(s_menu.items[0],"Open parent folder"));
 check_extended(s_menu.items[1],"Café");
 snapshot("rfid-folders",wide,palette);
 choose(3);assert(!strcmp(last_request.name,"Test.rfid")&&!strcmp(last_request.folder,"Box"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Z.rfid");
 complete(false);key(INPUT_BTN_OK);assert(s_page==1);
 choose(2);assert(!*last_request.name&&!strcmp(last_request.folder,"Box"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Café");fixture_status.files.is_folder[0]=true;
 complete(false);key(INPUT_BTN_OK);
 assert(!s_page&&!s_cursors);
 choose(1);assert(!strcmp(last_request.folder,"Box/Café"));
 fixture_status.files.count=2;
 strcpy(fixture_status.files.names[0],"One.rfid");
 strcpy(fixture_status.files.names[1],"Two");fixture_status.files.is_folder[1]=true;
 complete(false);key(INPUT_BTN_OK);assert(!strcmp(s_folder,"Box/Café"));
 const esp_err_t errors[]={ESP_ERR_NOT_SUPPORTED,ESP_ERR_INVALID_RESPONSE,ESP_ERR_INVALID_SIZE,ESP_ERR_NOT_FOUND};
 const char *messages[]={"Unsupported RFID file","Invalid RFID file","Invalid file size","File not found"};
 for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
  choose(1);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fail_retry=i==2;
  fixture_status.error=errors[i];tick(s_timer);fail_retry=false;settle();
  assert(has_text(s_screen,messages[i]));
  if(!i)snapshot("rfid-unsupported-file",wide,palette);
  if(i<3){
   assert(s_can_inspect_file&&has_text(s_screen,"Return"));
   if(i==2)assert(!s_retry_button.obj&&strstr(notice,"Left for file info"));
   else{
    assert(s_retry_button.obj&&has_text(s_screen,"File info"));
    inside(s_retry_button.obj,s_screen);inside(s_job_button.obj,s_screen);
   }
   if(!i){
    unsigned previous=requests;
    reject_request=true;key(INPUT_BTN_LEFT);reject_request=false;
    assert(s_can_inspect_file&&requests==previous&&!s_is_job_active);
    lv_obj_send_event(s_retry_button.obj,LV_EVENT_CLICKED,NULL);settle();
   }else key(INPUT_BTN_LEFT);
   assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!s_can_inspect_file);
   assert(!strcmp(last_request.name,"One.rfid")&&!strcmp(last_request.folder,"Box/Café"));
   assert(!last_request.record.length&&s_job_origin==RFID_VIEW_FILES);
   strcpy(fixture_status.report,i==1?"RFID  Legacy I40134\nInvalid length\nSize  512 bytes\n"
     "Modified\n2026-12-22 08:10:12\nIssue  Wrong length\nLine  33\nStored  33 bytes\nExpected  3 bytes":
     i?"RFID  Malformed\nSize  512 bytes\nModified\nUnavailable\nIssue  Embedded NUL\nLine  512":
     "RFID  Indala26\nLegacy I40134 converted\nSize  64 bytes\nModified\nUnavailable\nVersion  1\nStored  4 bytes");
   complete(false);key(INPUT_BTN_OK);settle();
   assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"Box/Café/One.rfid"));
   if(!i){
    assert(has_text(s_screen,"Legacy I40134 converted"));
    snapshot("rfid-legacy-info",wide,palette);
    menu_component_select(&s_menu,7);settle();check_report_row(7,"Stored  4 bytes");
   }else if(i==1){
    assert(s_menu.item_count==10&&has_text(s_screen,"Issue  Wrong length"));
    menu_component_select(&s_menu,9);settle();check_report_row(9,"Expected  3 bytes");
    snapshot("rfid-legacy-size",wide,palette);
   }else{
    menu_component_select(&s_menu,6);settle();check_report_row(6,"Line  512");
   }
   key(INPUT_BTN_BACK);
  }else{
   assert(!s_can_inspect_file&&!s_retry_button.obj);
   key(INPUT_BTN_LEFT);assert(s_view==RFID_VIEW_JOB);
   key(INPUT_BTN_OK);
  }
  assert(s_view==RFID_VIEW_FILES&&!s_has_file&&!strcmp(s_folder,"Box/Café")&&s_files.count==2);
 }
 const char *issues[]={"Legacy I40134 conversion required","Unsupported version","Unknown protocol",
   "Invalid file format","Wrong data length","Wrong I40134 length","Embedded NUL"};
 for(unsigned i=1;i<=RFID_FILE_PROBLEM_NUL;i++){
  choose(1);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=i<=RFID_FILE_PROBLEM_PROTOCOL?ESP_ERR_NOT_SUPPORTED:ESP_ERR_INVALID_RESPONSE;
  fixture_status.file_problem=(rfid_file_problem_t){.code=i,.line=i==RFID_FILE_PROBLEM_SYNTAX?0:512};
  tick(s_timer);settle();
  char details[60];
  snprintf(details,sizeof(details),"%s%s",issues[i-1],fixture_status.file_problem.line?"\nLine 512":"");
  assert(has_text(s_screen,details)&&s_can_inspect_file&&s_retry_button.obj);
  inside(s_job_detail,s_screen);inside(s_retry_button.obj,s_screen);
  if(i==RFID_FILE_PROBLEM_LEGACY)snapshot("rfid-legacy-line",wide,palette);
  if(i==RFID_FILE_PROBLEM_LEGACY_LENGTH)snapshot("rfid-length-line",wide,palette);
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&!s_has_file);
 }
 choose(1);assert(!strcmp(last_request.folder,"Box/Café")&&!strcmp(last_request.name,"One.rfid"));
 complete_load();
 check_extended(s_menu.items[0],"Box/Café/One.rfid");
 snapshot("rfid-nested-record",wide,palette);
 rfid_protocol_record_t original=s_record;
 choose(RECORD_EDIT_INDEX);enter_text("0702030405");answer(true);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.file_problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_EDIT_PROTOCOL,.line=17};
 fixture_status.error=ESP_ERR_INVALID_ARG;tick(s_timer);settle();
 assert(has_text(s_screen,"Protocol mismatch\nLine 17")&&s_can_inspect_file);
 snapshot("rfid-edit-mismatch",wide,palette);key(INPUT_BTN_LEFT);
 assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.name,"One.rfid"));
 strcpy(fixture_status.report,"RFID  Other protocol");
 complete(false);key(INPUT_BTN_OK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_RECORD&&s_has_file&&!memcmp(original.data,s_record.data,original.length));
 choose(RECORD_EDIT_INDEX);enter_text("0702030405");answer(true);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.file_problem=(rfid_file_problem_t){.code=RFID_FILE_PROBLEM_VERSION,.line=32};
 fixture_status.error=ESP_ERR_NOT_SUPPORTED;tick(s_timer);
 assert(has_text(s_screen,"Unsupported version\nLine 32"));key(INPUT_BTN_LEFT);
 assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.name,"One.rfid"));
 assert(!strcmp(last_request.folder,"Box/Café")&&s_has_file);
 strcpy(fixture_status.report,"RFID  Unsupported version");
 complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_RECORD&&s_has_file&&!strcmp(s_name,"One.rfid"));
 assert(!memcmp(original.data,s_record.data,original.length));
 choose(RECORD_EDIT_INDEX);enter_text("0102030405");
 check_extended(panel,"Box/Café/One.rfid");answer(true);
 assert(!strcmp(last_request.folder,"Box/Café")&&last_request.operation==RFID_OPERATION_EDIT);
 complete(false);key(INPUT_BTN_OK);
 choose(RECORD_DELETE_INDEX);assert(has_text(panel,"Box/Café/One.rfid\nEM-Micro EM4100"));
 snapshot("rfid-nested-delete",wide,palette);answer(true);
 assert(!strcmp(last_request.folder,"Box/Café")&&last_request.operation==RFID_OPERATION_DELETE);
 complete(false);assert(s_files.count==1&&s_files.is_folder[0]&&!strcmp(s_files.names[0],"Two"));
 key(INPUT_BTN_OK);assert(last_request.include_folders&&!strcmp(last_request.folder,"Box/Café"));
 complete(false);assert(s_view==RFID_VIEW_FILES&&s_menu.item_count==4&&has_text(s_screen,"No saved RFID files"));
 snapshot("rfid-folder-empty",wide,palette);
 choose(2);assert(last_request.include_folders&&!strcmp(last_request.folder,"Box/Café"));
 complete(false);key(INPUT_BTN_OK);choose(0);
 assert(!strcmp(last_request.folder,"Box"));complete(false);key(INPUT_BTN_OK);
 key(INPUT_BTN_BACK);assert(!*last_request.folder&&last_request.include_folders);
 complete(false);key(INPUT_BTN_OK);assert(!*s_folder);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
 choose(1);fixture_status.files.count=1;fixture_status.files.is_folder[0]=true;
 memset(fixture_status.files.names[0],'W',63);fixture_status.files.names[0][63]=0;
 complete(false);key(INPUT_BTN_OK);choose(0);
 fixture_status.files.count=2;
 memset(fixture_status.files.names[0],'A',58);strcpy(fixture_status.files.names[0]+58,".rfid");
 fixture_status.files.is_folder[1]=true;strcpy(fixture_status.files.names[1],"B");
 complete(false);settle();
 assert(s_status.stage==RFID_STAGE_FAILED&&has_text(s_screen,"Invalid file list"));
 key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_FILES&&!*s_folder&&s_files.count==1&&s_files.is_folder[0]);
 choose(0);
 fixture_status.files.count=1;
 memset(fixture_status.files.names[0],'A',58);strcpy(fixture_status.files.names[0]+58,".rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(strlen(s_folder)==63&&s_files.count==1&&!s_files.is_folder[0]);
 // Even a stale folder row injected after validation cannot exceed the path limit.
 s_files.count=2;s_files.is_folder[1]=true;strcpy(s_files.names[1],"B");
 build_view(RFID_VIEW_FILES);
 unsigned count=requests;choose(2);assert(requests==count&&s_view==RFID_VIEW_FILES);
 s_files.count=1;build_view(RFID_VIEW_FILES);
 choose(1);complete_load();
 choose(RECORD_DELETE_INDEX);settle();
 char full_path[128];snprintf(full_path,sizeof(full_path),"%s/%s",s_folder,s_name);
 assert(strlen(full_path)==127&&has_text(panel,full_path)&&has_text(panel,"EM-Micro EM4100"));
 inside(find_label(panel,full_path),panel);snapshot("rfid-folder-max",wide,palette);answer(false);
 unsigned prior=requests;
 for(int protocol=0;protocol<RFID_PROTOCOL_COUNT;protocol++){
   char label[RFID_PROTOCOL_LABEL_SIZE];assert(!rfid_protocol_label(protocol,label,sizeof(label)));
   s_record.protocol=protocol;
   confirm_file_change(false);settle();
   assert(has_text(panel,label)&&has_text(panel,full_path));inside(find_label(panel,label),panel);
   answer(false);
   s_record.length=rfid_protocol_info(protocol)->data_size;
   for(unsigned byte=0;byte<s_record.length;byte++)s_record.data[byte]=(uint8_t)(byte+1);
   encode_hex();
   activate(1);settle();
   assert(msgbox_is_open()&&has_text(panel,s_hex));
   inside(panel,s_screen);inside(find_label(panel,s_hex),panel);inside(btn_objs[0],panel);
   msgbox_close();settle();
   confirm_file_change(true);settle();
   assert(!btn_confirms[btn_sel]&&has_text(panel,label)&&has_text(panel,full_path));
   assert(has_text(panel,"01 02 03"));
   if(s_record.length>=7)assert(has_text(panel,"01 02 03 04 05 06 07"));
   assert(has_text(panel,"07 ...")==(s_record.length>7));
   assert(!has_text(panel,"07 08"));
   inside(find_label(panel,full_path),panel);
   inside(btn_objs[0],panel);inside(btn_objs[1],panel);inside(panel,s_screen);
   answer(false);
 }
 s_hex[0]=0;
 confirm_file_change(true);assert(!msgbox_is_open()&&requests==prior);
 encode_hex();
 s_record.protocol=RFID_PROTOCOL_AUTO;confirm_file_change(true);
 assert(!msgbox_is_open()&&strstr(notice,"Open the record")&&requests==prior);
 s_record.protocol=RFID_PROTOCOL_EM4100;s_record.length=5;encode_hex();
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES);
 reject_request=true;key(INPUT_BTN_BACK);reject_request=false;
 assert(s_view==RFID_VIEW_HOME&&!*s_folder&&!s_cursors&&!s_files.count);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_name_styles(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Office.RfId");
 complete(false);key(INPUT_BTN_OK);choose(0);complete_load();
 int style_row=s_menu.item_count-1;
 unsigned before=requests;
 assert(has_text(s_menu.items[style_row],"Name style")&&s_name_style==RFID_NAME_TOKEN);
 for(unsigned style=1;style<RFID_NAME_COUNT;style++){
  if(style==1)lv_obj_send_event(s_menu.items[style_row],LV_EVENT_CLICKED,NULL);
  else if(style==2)key(INPUT_BTN_RIGHT);
  else choose(style_row);
  settle();
  assert(s_menu.selected==style_row&&s_name_style==style&&has_text(s_menu.items[style_row],s_name_styles[style]));
  lv_obj_t *value=s_menu.val_labels[style_row];
  inside(value,s_menu.items[style_row]);
  assert(lv_obj_get_height(value)<=lv_font_get_line_height(&lv_font_montserrat_12));
  if(style==RFID_NAME_WORDS_FIRST)snapshot("rfid-name-style",wide,palette);
  if(style==RFID_NAME_DATE){
   suggestion_error=ESP_ERR_INVALID_STATE;choose(4);
   assert(!keyboard_is_open()&&strstr(notice,"clock")&&requests==before);
   suggestion_error=ESP_FAIL;choose(4);
   assert(!keyboard_is_open()&&strstr(notice,"unavailable")&&requests==before);
   suggestion_error=0;
  }
  choose(4);assert(keyboard_is_open()&&requested_style==style);
  char stem[32];snprintf(stem,sizeof(stem),"Example_%u",style);
  assert(!strcmp(lv_textarea_get_text(s_text),stem));
  keyboard_close();settle();assert(!keyboard_is_open()&&requests==before);
  menu_component_select(&s_menu,style_row);
 }
 key(INPUT_BTN_RIGHT);assert(s_name_style==RFID_NAME_TOKEN);
 key(INPUT_BTN_LEFT);assert(s_name_style==RFID_NAME_WORDS_FIRST);
 choose(RECORD_FILE_OR_RETRY_INDEX);assert(!strcmp(lv_textarea_get_text(s_text),"Office"));
 enter_text("Office");
 assert(last_request.operation==RFID_OPERATION_RENAME&&requests==before+1);
 assert(!strcmp(last_request.destination,"Office.RfId")&&!strcmp(last_request.name,last_request.destination));
 assert(has_text(s_screen,"Checking file"));
 complete(false);assert(has_text(s_screen,"Filename unchanged")&&!s_refresh_files);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_RECORD&&s_name_style==RFID_NAME_WORDS_FIRST);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
 ui_rfid_menu_open();assert(s_name_style==RFID_NAME_TOKEN);
 choose(2);choose(1);enter_text("0102030405");choose(2);
 assert(s_view==RFID_VIEW_RECORD&&!s_has_file);
 choose(s_menu.item_count-1);assert(s_name_style==RFID_NAME_DATE&&!msgbox_is_open());
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void complete_location(unsigned position){
 rfid_file_page_t *files=&fixture_status.files;
 unsigned first=position-position%RFID_FILE_PAGE_SIZE;
 files->position=position;
 files->count=RFID_FILE_PAGE_SIZE;
 files->has_more=first+files->count<RFID_FILE_SCAN_MAX;
 if(first)snprintf(files->cursor,sizeof(files->cursor),"Item_%04u.rfid",first-1);
 for(unsigned i=0;i<files->count;i++){
  snprintf(files->names[i],RFID_FILE_NAME_SIZE,"Item_%04u.rfid",first+i);
 }
 complete(false);
}
static void search_results(void){
 fixture_status.paths=(rfid_file_paths_t){.count=4,.has_more=true,.entries={
  {.name="Test.raw"},{.folder="Box",.name="OtherTest.rfid"},
  {.folder="Box/Café",.name="Test.RFID"},{.folder="Office",.name="Test.raw"}}};
 complete(false);settle();
}
static void check_archive_search(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);
 assert(s_menu.item_count==EXTRA_COUNT&&has_text(s_screen,"Browse archive"));
 unsigned before=requests;
 reject_request=true;choose(EXTRA_ARCHIVE);reject_request=false;
 assert(requests==before&&s_view==RFID_VIEW_EXTRA&&!s_is_archive);
 choose(EXTRA_ARCHIVE);
 assert(s_view==RFID_VIEW_JOB&&s_is_archive&&last_request.is_archive);
 assert(last_request.operation==RFID_OPERATION_SEARCH&&!strcmp(last_request.query,"."));
 assert(!last_request.folder[0]&&!last_request.name[0]);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=ESP_ERR_NOT_FOUND;tick(s_timer);
 assert(has_text(s_screen,"Archive not found"));key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_EXTRA&&!s_is_archive);choose(EXTRA_ARCHIVE);search_results();
 assert(s_view==RFID_VIEW_PATHS&&s_is_archive&&has_text(s_screen,"Archive root"));
 assert(has_text(s_screen,"All files"));check_display(s_screen);snapshot("rfid-archive-page",wide,palette);
 before=requests;s_search_page=SEARCH_PAGE_LIMIT-1;select_match(4);
 assert(requests==before&&strstr(notice,"Archive changed")&&s_is_archive);
 s_search_page=0;
 choose(2);assert(s_view==RFID_VIEW_PATH&&s_menu.item_count==1);
 assert(has_text(s_screen,"File information")&&!has_text(s_screen,"Show in folder"));
 assert(!has_text(s_screen,"Move to folder")&&!has_text(s_screen,"Delete file"));
 check_display(s_screen);snapshot("rfid-archive-item",wide,palette);
 before=requests;
 for(unsigned i=PATH_OPEN;i<=PATH_COUNT;i++)path_action(i);
 assert(requests==before&&!keyboard_is_open()&&s_view==RFID_VIEW_PATH);
 choose(PATH_INFO);assert(last_request.is_archive&&last_request.operation==RFID_OPERATION_FILE_INFO);
 assert(!strcmp(last_request.name,"Test.RFID")&&!strcmp(last_request.folder,"Box/Café"));
 strcpy(fixture_status.report,"RFID  Indala26\nLegacy I40134 converted");complete(false);key(INPUT_BTN_OK);
 assert(has_text(s_screen,RFID_FILE_ARCHIVE_DIRECTORY)&&s_view==RFID_VIEW_REPORT);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_PATH);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_PATHS&&s_menu.selected==2);choose(4);
 assert(last_request.is_archive&&!strcmp(last_request.folder,"Office"));
 assert(!strcmp(last_request.name,"Test.raw")&&!strcmp(last_request.query,"."));
 fixture_status.paths.count=1;strcpy(fixture_status.paths.entries[0].name,"Test.raw");
 strcpy(fixture_status.paths.entries[0].folder,"Z/ASSETS");complete(false);
 assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Invalid results"));key(INPUT_BTN_BACK);
 assert(s_is_archive&&!s_search_page&&s_paths.count==4);choose(4);
 fixture_status.paths.count=1;strcpy(fixture_status.paths.entries[0].name,"Test.raw");
 strcpy(fixture_status.paths.entries[0].folder,"Z");complete(false);
 assert(s_search_page==1&&s_search_cursor&&s_is_archive);choose(0);
 assert(s_menu.item_count==2&&has_text(s_screen,"Analyze RAW file"));
 check_display(s_screen);snapshot("rfid-archive-actions",wide,palette);choose(PATH_OPEN);
 assert(last_request.is_archive&&last_request.operation==RFID_OPERATION_RAW_ANALYZE);
 assert(!strcmp(last_request.folder,"Z")&&!strcmp(last_request.name,"Test.raw"));
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=ESP_ERR_INVALID_RESPONSE;tick(s_timer);
 assert(s_can_inspect_file);key(INPUT_BTN_LEFT);
 assert(last_request.is_archive&&last_request.operation==RFID_OPERATION_FILE_INFO);
 assert(!strcmp(last_request.folder,"Z")&&!strcmp(last_request.name,"Test.raw"));
 strcpy(fixture_status.report,"Header  Malformed");complete(false);key(INPUT_BTN_OK);
 key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);assert(s_search_cursor&&s_is_archive&&s_search_page==1);
 choose(1);assert(last_request.is_archive&&!last_request.folder[0]&&!last_request.name[0]);
 search_results();choose(5);assert(keyboard_is_open()&&!*lv_textarea_get_text(s_text));
 enter_text("Missing");assert(last_request.is_archive&&!strcmp(last_request.query,"Missing"));
 complete(false);assert(s_view==RFID_VIEW_PATHS&&has_text(s_screen,"No matching files"));
 choose(0);assert(!strcmp(lv_textarea_get_text(s_text),"Missing"));enter_text("Test");
 assert(last_request.is_archive);search_results();key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_EXTRA&&!s_is_archive&&!s_query[0]&&!s_paths.count);
 choose(EXTRA_SEARCH);enter_text("Test");assert(!last_request.is_archive);
 search_results();choose(2);assert(has_text(s_screen,"Move to folder"));
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_search(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);
 unsigned before=requests;
 void *session=(void *)(uintptr_t)s_generation;
 search_submit("Test",(void *)(uintptr_t)(s_generation-1));search_submit("bad/name",session);
 assert(requests==before);
 choose(EXTRA_SEARCH);assert(keyboard_is_open()&&s_config.max_chars==63);
 reject_request=true;enter_text("Test");reject_request=false;
 assert(s_view==RFID_VIEW_EXTRA&&requests==before);
 choose(EXTRA_SEARCH);enter_text("tEst");
 assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_SEARCH);
 assert(!strcmp(last_request.query,"tEst")&&!*last_request.name&&!*last_request.folder);
 assert(has_text(s_screen,"Searching folders"));search_results();
 before=requests;s_search_page=SEARCH_PAGE_LIMIT-1;select_match(4);
 assert(requests==before&&strstr(notice,"Library changed")&&!s_is_archive);s_search_page=0;
 assert(s_view==RFID_VIEW_PATHS&&s_menu.item_count==6&&!s_search_cursor&&!s_search_page);
 assert(has_text(s_screen,"Box/Café")&&has_text(s_screen,"Test.RFID"));
 menu_component_select(&s_menu,2);settle();snapshot("rfid-search",wide,palette);
 choose(4);assert(!strcmp(last_request.folder,"Office")&&!strcmp(last_request.name,"Test.raw"));
 fixture_status.paths.count=1;strcpy(fixture_status.paths.entries[0].name,"Test.raw");
 complete(false);assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Invalid results"));
 key(INPUT_BTN_BACK);assert(s_paths.count==4&&s_menu.selected==4&&!s_search_cursor);
 choose(4);fixture_status.paths.count=1;strcpy(fixture_status.paths.entries[0].name,"Test.raw");
 strcpy(fixture_status.paths.entries[0].folder,"Z");
 fail_cursor=true;complete(false);fail_cursor=false;
 assert(has_text(s_screen,"Not enough memory")&&!s_search_cursor&&!s_search_page);key(INPUT_BTN_OK);
 choose(4);fixture_status.paths.count=1;strcpy(fixture_status.paths.entries[0].name,"Test.raw");
 strcpy(fixture_status.paths.entries[0].folder,"Z");complete(false);
 assert(s_view==RFID_VIEW_PATHS&&s_paths.count==1&&s_search_page==1&&s_search_cursor);
 choose(0);assert(s_view==RFID_VIEW_PATH&&has_text(s_screen,"Z/Test.raw"));
 choose(1);assert(last_request.operation==RFID_OPERATION_RAW_ANALYZE&&!strcmp(last_request.folder,"Z"));
 strcpy(fixture_status.report,"Pairs  1");complete(false);key(INPUT_BTN_OK);
 assert(has_text(s_screen,"Z/Test.raw"));key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_PATHS&&s_search_page==1&&s_search_cursor);
 choose(1);assert(!*last_request.name&&!*last_request.folder&&!strcmp(last_request.query,"tEst"));
 key(INPUT_BTN_BACK);fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;
 tick(s_timer);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_PATHS&&s_search_page==1&&s_search_cursor);
 choose(1);search_results();assert(s_view==RFID_VIEW_PATHS&&!s_search_page&&!s_search_cursor);
 choose(5);enter_text("Missing");complete(false);
 assert(has_text(s_screen,"No matching files"));choose(0);enter_text("tEst");search_results();
 lv_obj_send_event(s_menu.items[2],LV_EVENT_CLICKED,NULL);settle();
 assert(s_view==RFID_VIEW_PATH&&has_text(s_screen,"Box/Café/Test.RFID"));
 snapshot("rfid-search-file",wide,palette);choose(0);
 assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.folder,"Box/Café"));
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_NOT_FOUND;
 tick(s_timer);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_PATH);
 choose(1);assert(last_request.operation==RFID_OPERATION_LOCATE&&last_request.include_folders);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.RFID");
 fixture_status.files.is_folder[0]=true;complete(false);
 assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Entry not found"));key(INPUT_BTN_OK);
 choose(1);fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.RFID");complete(false);
 assert(s_view==RFID_VIEW_FILES&&s_menu.selected==1&&!s_depth&&!strcmp(s_folder,"Box/Café"));
 assert(!s_search_cursor&&!s_query[0]&&!s_paths.count&&!s_has_file);
 key(INPUT_BTN_BACK);assert(!strcmp(last_request.folder,"Box"));complete(false);key(INPUT_BTN_OK);
 assert(!strcmp(s_folder,"Box"));ui_rfid_menu_stop();lv_obj_delete(s_screen);
 ui_rfid_menu_open();choose(3);choose(EXTRA_SEARCH);enter_text(".raw");assert(!strcmp(last_request.query,".raw"));
 complete(false);assert(s_view==RFID_VIEW_PATHS);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA&&!s_paths.count&&!s_query[0]&&!s_ticket);
 choose(EXTRA_SEARCH);enter_text("test");search_results();choose(4);complete(false);
 assert(s_search_page&&s_search_cursor);ui_rfid_menu_stop();
 assert(!s_search_cursor&&!s_query[0]&&!s_paths.count);lv_obj_delete(s_screen);
}
static void favorite_page(rfid_favorite_action_t action,unsigned position,unsigned total,
                          const char *first,const char *second,const char *third,const char *fourth){
 assert(last_request.operation==RFID_OPERATION_FAVORITES&&last_request.favorite.action==action);
 const char *names[]={first,second,third,fourth};
 rfid_file_favorites_t *result=&fixture_status.favorites;
 result->action=action;result->position=position;result->total=total;
 result->paths.has_more=(position/4+1)*4<total;
 for(unsigned i=0;i<4&&names[i];i++){
  strcpy(result->paths.entries[i].folder,"Lab");
  strcpy(result->paths.entries[i].name,names[i]);result->paths.count++;
 }
 complete(false);settle();assert(s_view==RFID_VIEW_FAVORITES&&s_menu.selected==position%4);
}
static void check_raw_location(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);choose(EXTRA_FAVORITES);
 favorite_page(RFID_FAVORITE_LIST,0,3,"B.rfid","Test.raw","C.rfid",NULL);
 choose(1);assert(has_text(s_screen,"Show in folder")&&has_text(s_screen,"Analyze RAW file"));
 assert(s_menu.item_count==PATH_COUNT+3&&has_text(s_menu.items[PATH_COUNT],"Move up"));
 menu_component_select(&s_menu,s_menu.item_count-1);settle();snapshot("rfid-raw-show",wide,palette);
 key(INPUT_BTN_OK);assert(last_request.operation==RFID_OPERATION_RAW_LOCATE&&s_requires_file);
 assert(!strcmp(last_request.folder,"Lab")&&!strcmp(last_request.name,"Test.raw"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.raw");
 fixture_status.files.is_folder[0]=true;complete(false);
 assert(has_text(s_screen,"Entry not found")&&!s_is_raw_browser);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_PATH);key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
 choose(EXTRA_SEARCH);enter_text("Test");search_results();choose(3);
 assert(s_menu.item_count==PATH_COUNT+1&&has_text(s_screen,"Show in folder"));
 choose(PATH_COUNT);assert(last_request.operation==RFID_OPERATION_RAW_LOCATE&&s_requires_file);
 assert(!strcmp(last_request.folder,"Office")&&!strcmp(last_request.name,"Test.raw"));
 fixture_status.files.count=1;fixture_status.files.position=16;
 strcpy(fixture_status.files.cursor,"R.raw");strcpy(fixture_status.files.names[0],"Test.raw");
 complete(false);settle();
 assert(s_view==RFID_VIEW_FILES&&s_is_raw_browser&&s_menu.selected==1&&s_page==2);
 assert(!s_paths.count&&!s_has_file&&!s_search_cursor&&!strcmp(s_folder,"Office"));
 snapshot("rfid-raw-located",wide,palette);
 key(INPUT_BTN_RIGHT);assert(!has_text(s_screen,"Show in folder"));key(INPUT_BTN_BACK);
 choose(2);assert(last_request.operation==RFID_OPERATION_RAW_LOCATE&&!strcmp(last_request.name,"R.raw"));
 fixture_status.files.count=8;fixture_status.files.position=15;fixture_status.files.has_more=true;
 strcpy(fixture_status.files.cursor,"A.raw");
 for(unsigned i=0;i<7;i++)snprintf(fixture_status.files.names[i],RFID_FILE_NAME_SIZE,"B%u.raw",i);
 strcpy(fixture_status.files.names[7],"R.raw");complete(false);
 assert(has_text(s_screen,"Page 2   Row 8"));key(INPUT_BTN_OK);assert(s_page==1&&s_menu.selected==8);
 choose(9);assert(last_request.operation==RFID_OPERATION_RAW_LIST&&!strcmp(last_request.name,"R.raw"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.raw");complete(false);
 key(INPUT_BTN_OK);choose(1);assert(last_request.operation==RFID_OPERATION_RAW_ANALYZE);
 strcpy(fixture_status.report,"Pairs  1");complete(false);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"Office/Test.raw"));
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_favorites(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);reject_request=true;choose(EXTRA_FAVORITES);reject_request=false;
 assert(s_view==RFID_VIEW_EXTRA);
 choose(EXTRA_FAVORITES);assert(has_text(s_screen,"Checking favorites"));
 assert(!last_request.favorite.page&&!*last_request.name&&!*last_request.folder);
 favorite_page(RFID_FAVORITE_LIST,0,0,NULL,NULL,NULL,NULL);
 assert(has_text(s_screen,"No favorites")&&s_menu.item_count==2);choose(1);
 favorite_page(RFID_FAVORITE_LIST,0,5,"A.raw","B.rfid","C.rfid","D.raw");
 assert(s_menu.item_count==6&&has_text(s_screen,"Favorites  1/2"));
 snapshot("rfid-favorites",wide,palette);
 choose(0);assert(s_view==RFID_VIEW_PATH&&s_path_origin==RFID_VIEW_FAVORITES);
 assert(has_text(s_screen,"Remove favorite")&&!has_text(s_screen,"Move up")&&has_text(s_screen,"Move down"));
 choose(PATH_COUNT);assert(last_request.favorite.action==RFID_FAVORITE_DOWN);
 assert(!strcmp(last_request.folder,"Lab")&&!strcmp(last_request.name,"A.raw"));
 favorite_page(RFID_FAVORITE_DOWN,1,5,"B.rfid","A.raw","C.rfid","D.raw");
 choose(1);choose(PATH_OPEN);assert(last_request.operation==RFID_OPERATION_RAW_ANALYZE);
 strcpy(fixture_status.report,"Pairs  1");complete(false);key(INPUT_BTN_OK);
 assert(has_text(s_screen,"Lab/A.raw"));key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_FAVORITES&&s_menu.selected==1);choose(4);
 assert(last_request.favorite.page==1);key(INPUT_BTN_BACK);
 assert(fixture_status.stage==RFID_STAGE_STOPPING);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;tick(s_timer);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_FAVORITES&&s_menu.selected==4&&s_paths.count==4);
 choose(4);favorite_page(RFID_FAVORITE_LIST,4,5,"E.rfid",NULL,NULL,NULL);
 assert(s_menu.item_count==3);choose(1);assert(!last_request.favorite.page);
 favorite_page(RFID_FAVORITE_LIST,0,5,"B.rfid","A.raw","C.rfid","D.raw");
 choose(4);favorite_page(RFID_FAVORITE_LIST,4,5,"E.rfid",NULL,NULL,NULL);choose(0);
 assert(has_text(s_screen,"Move up")&&!has_text(s_screen,"Move down"));
 choose(PATH_COUNT);favorite_page(RFID_FAVORITE_UP,3,5,"B.rfid","A.raw","C.rfid","E.rfid");
 choose(3);assert(has_text(s_screen,"Move up")&&has_text(s_screen,"Move down"));
 menu_component_select(&s_menu,PATH_COUNT+1);settle();snapshot("rfid-favorite-order",wide,palette);
 choose(PATH_COUNT+1);favorite_page(RFID_FAVORITE_DOWN,4,5,"E.rfid",NULL,NULL,NULL);
 choose(0);choose(PATH_FAVORITE);favorite_page(RFID_FAVORITE_UNPIN,3,4,"B.rfid","A.raw","C.rfid","D.raw");
 assert(!s_paths.has_more&&s_menu.selected==3);
 choose(0);choose(PATH_OPEN);
 assert(last_request.operation==RFID_OPERATION_LOCATE&&!strcmp(last_request.folder,"Lab"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"B.rfid");complete(false);
 assert(s_view==RFID_VIEW_FILES&&!s_favorite_total&&!s_paths.count);
 key(INPUT_BTN_RIGHT);assert(has_text(s_screen,"Add to favorites"));
 const int errors[]={ESP_ERR_INVALID_SIZE,ESP_ERR_NO_MEM,ESP_ERR_NOT_FOUND,ESP_ERR_INVALID_STATE};
 const char *messages[]={"Pin or folder limit","Not enough memory","File or page missing","Check microSD"};
 for(unsigned i=0;i<4;i++){
  choose(PATH_FAVORITE);assert(last_request.favorite.action==RFID_FAVORITE_PIN);
  fixture_status.stage=RFID_STAGE_FAILED;fixture_status.active=false;fixture_status.error=errors[i];
  tick(s_timer);assert(has_text(s_screen,messages[i]));key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_PATH&&!strcmp(s_selected_path.name,"B.rfid"));
 }
 choose(PATH_FAVORITE);favorite_page(RFID_FAVORITE_PIN,0,1,"B.rfid",NULL,NULL,NULL);
 assert(!*s_folder&&!s_has_page&&!s_depth);choose(0);choose(PATH_FAVORITE);
 fixture_status.ticket++;fixture_status.active=false;tick(s_timer);
 assert(has_text(s_screen,"Check favorites first")&&!s_paths.count);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA);
 choose(EXTRA_FAVORITES);favorite_page(RFID_FAVORITE_LIST,0,1,"B.rfid",NULL,NULL,NULL);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA&&!s_paths.count&&!s_favorite_total);
 choose(EXTRA_FAVORITES);unsigned before=stops;ui_rfid_menu_stop();
 assert(stops==before+1&&!s_timer&&!s_paths.count);fixture_status.active=false;
 lv_obj_delete(s_screen);
}
static void check_organization(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);unsigned before=requests;
 void *session=(void *)(uintptr_t)s_generation;
 folder_submit("Box",(void *)(uintptr_t)(s_generation-1));folder_submit(NULL,session);
 folder_submit("Assets/Bad",session);folder_submit("/Box",session);assert(requests==before);
 choose(EXTRA_CREATE_FOLDER);assert(keyboard_is_open()&&s_config.mode==KEYBOARD_TEXT);
 enter_text("Box/Items");assert(last_request.operation==RFID_OPERATION_CREATE_FOLDER);
 assert(!strcmp(last_request.folder,"Box/Items")&&!last_request.timeout_ms&&!last_request.name[0]);
 assert(has_text(s_screen,"Creating folder"));complete(false);
 assert(has_text(s_screen,"Folder created"));key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA);
 choose(EXTRA_CREATE_FOLDER);enter_text("Box/Items");
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=RFID_FILE_ERR_NAME_IN_USE;
 tick(s_timer);assert(has_text(s_screen,"Destination in use"));key(INPUT_BTN_OK);
 choose(EXTRA_SEARCH);enter_text("Test");search_results();choose(2);
 assert(s_menu.item_count==PATH_COUNT&&s_view==RFID_VIEW_PATH);
 before=requests;choose(PATH_MOVE);enter_text("box/Café");assert(s_view==RFID_VIEW_PATH);
 choose(PATH_MOVE);enter_text("/");assert(s_view==RFID_VIEW_REVIEW&&s_menu.selected==REVIEW_CANCEL);
 assert(!s_review_destination[0]&&s_menu.item_count==REVIEW_COUNT);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_PATH&&requests==before);
 choose(PATH_MOVE);enter_text("Box/Items");assert(has_text(s_screen,"Box/Items"));
 settle();snapshot("rfid-review-move",wide,palette);
 choose(REVIEW_SOURCE);assert(s_view==RFID_VIEW_REVIEW&&requests==before);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_PATH&&!s_review_destination[0]);
 choose(PATH_MOVE);enter_text("/");
 reject_request=true;choose(REVIEW_CONFIRM);reject_request=false;
 assert(s_view==RFID_VIEW_REVIEW&&requests==before);
 choose(REVIEW_CONFIRM);assert(last_request.operation==RFID_OPERATION_MOVE&&requests==before+1);
 assert(!strcmp(last_request.folder,"Box/Café")&&!strcmp(last_request.name,"Test.RFID"));
 assert(!last_request.destination[0]&&!last_request.timeout_ms&&has_text(s_screen,"Moving file"));
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_NOT_FOUND;
 tick(s_timer);assert(has_text(s_screen,"Missing file or folder"));key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_PATH&&s_paths.count==4);
 choose(PATH_MOVE);enter_text("/");choose(REVIEW_CONFIRM);complete(false);
 assert(has_text(s_screen,"File moved")&&!s_paths.count&&!s_query[0]);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_EXTRA);key(INPUT_BTN_BACK);choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"A.rfid");complete(false);key(INPUT_BTN_OK);
 key(INPUT_BTN_RIGHT);choose(PATH_OPEN);assert(last_request.operation==RFID_OPERATION_LOAD);complete_load();
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES);
 key(INPUT_BTN_RIGHT);choose(PATH_MOVE);enter_text("Box");choose(REVIEW_CONFIRM);
 assert(!strcmp(last_request.destination,"Box")&&!last_request.folder[0]);
 key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
 complete(false);assert(s_refresh_files&&s_is_return_pending&&!s_has_file);
 key(INPUT_BTN_OK);assert(last_request.operation==RFID_OPERATION_LIST&&s_is_job_active);
 complete(false);assert(s_view==RFID_VIEW_FILES&&s_has_page&&!s_refresh_files&&!s_files.count);
 key(INPUT_BTN_BACK);choose(3);choose(EXTRA_SEARCH);enter_text("Test");search_results();choose(0);
 choose(PATH_MOVE);enter_text("Lab");choose(REVIEW_CONFIRM);
 assert(!strcmp(last_request.name,"Test.raw"));
 before=requests;fixture_status.ticket++;fixture_status.active=false;tick(s_timer);
 assert(has_text(s_screen,"Check library first")&&s_is_folder_unconfirmed&&!s_paths.count);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA&&requests==before);
 ui_rfid_menu_stop();assert(!s_selected_path.name[0]&&!s_review_destination[0]);lv_obj_delete(s_screen);
 ui_rfid_menu_open();choose(3);folder_submit("Lab",session);assert(requests==before);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_archive_changes(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(3);choose(EXTRA_SEARCH);enter_text("Test");search_results();choose(2);
 void *session=(void *)(uintptr_t)s_generation;
 unsigned before=requests;
 assert(has_text(s_screen,"Rename file")&&has_text(s_screen,"Delete file"));
 path_rename_submit("New.rfid",(void *)(uintptr_t)(s_generation-1));
 path_rename_submit(NULL,session);path_rename_submit("Test.rfid",session);
 path_rename_submit("Test.raw",session);path_rename_submit("/bad.rfid",session);
 assert(requests==before&&s_view==RFID_VIEW_PATH);
 choose(PATH_RENAME);assert(keyboard_is_open()&&!strcmp(lv_textarea_get_text(s_text),"Test.RFID"));
 enter_text("Old.rfid");assert(s_view==RFID_VIEW_REVIEW&&s_menu.selected==REVIEW_CANCEL);
 assert(has_text(s_screen,"Box/Café")&&has_text(s_screen,"Test.RFID")&&has_text(s_screen,"Old.rfid"));
 assert(has_text(s_screen,"Confirm rename")&&s_menu.item_count==REVIEW_COUNT);
 settle();snapshot("rfid-review-rename",wide,palette);
 choose(REVIEW_TARGET);assert(s_view==RFID_VIEW_REVIEW);
 menu_component_select(&s_menu,REVIEW_CONFIRM);settle();
 inside(s_menu.items[REVIEW_TARGET],s_menu.items_cont);
 assert(has_text(s_menu.items[REVIEW_TARGET],"Old.rfid"));
 snapshot("rfid-confirm-rename",wide,palette);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_PATH&&!s_review_destination[0]&&requests==before);
 choose(PATH_DELETE);assert(s_view==RFID_VIEW_REVIEW&&s_menu.selected==REVIEW_CANCEL);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_PATH&&requests==before);
 path_rename_submit("Archive.rfid",session);choose(REVIEW_CONFIRM);
 assert(last_request.operation==RFID_OPERATION_RENAME&&s_is_path_change&&!last_request.record.length);
 assert(!strcmp(last_request.name,"Test.RFID")&&!strcmp(last_request.folder,"Box/Café"));
 assert(!strcmp(last_request.destination,"Archive.rfid")&&!last_request.timeout_ms);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=RFID_FILE_ERR_NAME_IN_USE;tick(s_timer);
 assert(has_text(s_screen,"Destination in use")&&!has_name_conflict());
 key(INPUT_BTN_OK);assert(!keyboard_is_open()&&s_view==RFID_VIEW_PATH&&s_paths.count==4);
 path_rename_submit("Archive.rfid",session);
 assert(s_menu.selected==REVIEW_CANCEL);choose(REVIEW_CONFIRM);complete(false);
 assert(has_text(s_screen,"File renamed")&&!s_has_file&&!s_is_return_pending&&!s_paths.count);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_EXTRA&&!s_selected_path.name[0]);
 choose(EXTRA_FAVORITES);favorite_page(RFID_FAVORITE_LIST,0,1,"Broken.rfid",NULL,NULL,NULL);
 choose(0);choose(PATH_DELETE);choose(REVIEW_CONFIRM);
 assert(last_request.operation==RFID_OPERATION_DELETE&&!last_request.destination[0]);
 assert(!strcmp(last_request.name,"Broken.rfid")&&!strcmp(last_request.folder,"Lab"));
 complete(false);assert(!s_is_return_pending&&!s_favorite_total&&!s_paths.count);
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_EXTRA);
 choose(EXTRA_RAW);fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"A.raw");
 complete(false);key(INPUT_BTN_OK);key(INPUT_BTN_RIGHT);
 assert(s_view==RFID_VIEW_PATH&&s_is_raw_browser);
 before=requests;path_rename_submit("A.RAW",session);path_rename_submit("A.rfid",session);
 assert(s_view==RFID_VIEW_PATH&&requests==before);
 choose(PATH_RENAME);enter_text("Other.RAW");choose(REVIEW_CONFIRM);
 assert(s_is_path_change&&last_request.operation==RFID_OPERATION_RAW_RENAME);
 assert(!strcmp(last_request.destination,"Other.RAW")&&!strcmp(last_request.name,"A.raw"));
 assert(has_text(s_screen,"Rename RAW file")&&!last_request.folder[0]);
 complete(false);assert(s_is_return_pending&&!s_has_file&&!s_has_page&&!s_files.count);
 key(INPUT_BTN_BACK);assert(last_request.operation==RFID_OPERATION_RAW_LIST&&!s_is_path_change);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Other.RAW");
 complete(false);assert(s_view==RFID_VIEW_FILES&&s_is_raw_browser);
 key(INPUT_BTN_RIGHT);choose(PATH_DELETE);
 assert(has_text(s_screen,"Cannot be undone")&&has_text(s_screen,"Other.RAW"));
 menu_component_select(&s_menu,REVIEW_CONFIRM);settle();
 inside(s_menu.items[REVIEW_TARGET],s_menu.items_cont);
 assert(has_text(s_menu.items[REVIEW_TARGET],"Other.RAW"));
 snapshot("rfid-review-delete",wide,palette);
 key(INPUT_BTN_OK);assert(last_request.operation==RFID_OPERATION_RAW_DELETE&&!last_request.destination[0]);
 assert(has_text(s_screen,"Delete RAW file")&&has_text(s_screen,"Deleting file"));
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_INVALID_RESPONSE;
 tick(s_timer);assert(has_text(s_screen,"Check favorites index")&&s_has_page);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_PATH);choose(PATH_DELETE);assert(s_menu.selected==REVIEW_CANCEL);
 choose(REVIEW_CONFIRM);complete(false);assert(has_text(s_screen,"File deleted")&&!s_files.count);
 key(INPUT_BTN_OK);assert(last_request.operation==RFID_OPERATION_RAW_LIST);
 complete(false);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA);
 key(INPUT_BTN_BACK);choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Legacy.rfid");
 complete(false);key(INPUT_BTN_OK);key(INPUT_BTN_RIGHT);choose(PATH_DELETE);choose(REVIEW_CONFIRM);
 before=requests;fixture_status.ticket++;fixture_status.active=false;tick(s_timer);
 assert(has_text(s_screen,"Check library first")&&!s_is_return_pending&&!s_files.count);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES&&!s_has_page&&requests==before);
 ui_rfid_menu_stop();assert(!s_is_path_change&&!s_review_destination[0]);lv_obj_delete(s_screen);
 ui_rfid_menu_open();path_rename_submit("Discard.rfid",session);assert(requests==before);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_locate(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;fixture_status.files.has_more=true;
 strcpy(fixture_status.files.names[0],"First.rfid");
 complete(false);key(INPUT_BTN_OK);choose(1);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Lab");
 fixture_status.files.is_folder[0]=true;complete(false);key(INPUT_BTN_OK);
 choose(0);fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(s_depth==1&&s_parents[0].cursors&&!s_cursors&&s_menu.item_count==5);
 unsigned before=requests;
 void *session=(void *)(uintptr_t)s_generation;
 find_submit("Test.rfid",(void *)(uintptr_t)(s_generation-1));
 char long_name[65];memset(long_name,'X',64);long_name[64]=0;
 find_submit(long_name,session);find_submit("",session);assert(requests==before);
 assert(has_text(s_menu.items[3],"Find in library"));
 lv_obj_send_event(s_menu.items[3],LV_EVENT_CLICKED,NULL);settle();
 assert(keyboard_is_open()&&s_config.mode==KEYBOARD_FILENAME&&s_config.max_chars==63);
 snapshot("rfid-find-entry",wide,palette);
 enter_text("Item_4095.rfid");assert(requests==before+1);
 assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Finding entry"));
 assert(last_request.operation==RFID_OPERATION_LOCATE&&last_request.include_folders);
 assert(!strcmp(last_request.folder,"Lab")&&!strcmp(last_request.name,"Item_4095.rfid"));
 assert(!last_request.timeout_ms&&last_request.protocol==RFID_PROTOCOL_AUTO);
 find_submit("X",session);assert(requests==before+1);
 fail_history=true;complete_location(4095);fail_history=false;
 assert(!s_page&&!s_cursors&&s_depth==1&&!s_open_after_list&&has_text(s_screen,"Not enough memory"));
 assert(!strcmp(s_files.names[0],"Test.rfid"));key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_FILES&&s_menu.selected==3);
 choose(3);enter_text("Missing.rfid");
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_NOT_FOUND;
 tick(s_timer);assert(has_text(s_screen,"Entry not found")&&!s_open_after_list);
 snapshot("rfid-missing-entry",wide,palette);key(INPUT_BTN_OK);assert(s_menu.selected==3);
 choose(3);enter_text("Other.rfid");complete_location(4095);
 assert(!s_page&&!s_cursors&&!s_open_after_list&&has_text(s_screen,"Invalid file list"));
 key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&!strcmp(s_files.names[0],"Test.rfid"));
 choose(3);enter_text("Item_4095.rfid");before=requests;complete_location(4095);
 assert(s_view==RFID_VIEW_FILES&&requests==before&&s_menu.selected==8&&s_page==511);
 assert(!strcmp(s_files.names[7],"Item_4095.rfid")&&!s_has_file);
 assert(s_cursor_capacity==512&&!strcmp(s_cursors[511],"Item_4087.rfid")&&!s_cursors[510][0]);
 assert(s_depth==1&&!strcmp(s_parents[0].cursors[1],"First.rfid"));
 settle();inside(s_menu.items[8],s_menu.items_cont);snapshot("rfid-located-last",wide,palette);
 choose(9);assert(last_request.operation==RFID_OPERATION_LOCATE);
 assert(!strcmp(last_request.name,"Item_4087.rfid")&&!s_open_after_list);
 key(INPUT_BTN_BACK);
 fixture_status.stage=RFID_STAGE_CANCELLED;fixture_status.active=false;
 tick(s_timer);key(INPUT_BTN_OK);assert(s_page==511&&s_menu.selected==9);
 assert(!strcmp(s_cursors[511],"Item_4087.rfid"));
 choose(9);complete_location(4087);assert(has_text(s_screen,"Page 511   Row 8"));
 key(INPUT_BTN_OK);assert(s_page==510&&s_menu.selected==8);
 choose(9);assert(last_request.operation==RFID_OPERATION_LIST&&!strcmp(last_request.name,"Item_4087.rfid"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"New.rfid");
 complete(false);key(INPUT_BTN_OK);assert(s_page==511);
 choose(2);assert(last_request.operation==RFID_OPERATION_LIST&&!strcmp(last_request.name,"Item_4079.rfid"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.rfid");
 complete(false);key(INPUT_BTN_OK);assert(s_page==510);
 assert(s_view==RFID_VIEW_FILES&&s_files.count==1&&!strcmp(s_files.names[0],"Test.rfid"));
 choose(1);assert(last_request.operation==RFID_OPERATION_LOAD&&!strcmp(last_request.name,"Test.rfid"));
 complete_load();choose(RECORD_FILE_OR_RETRY_INDEX);enter_text("Item_0013");
 complete(false);key(INPUT_BTN_BACK);
 assert(last_request.operation==RFID_OPERATION_LOCATE&&!strcmp(last_request.folder,"Lab"));
 assert(!strcmp(last_request.name,"Item_0013.rfid")&&s_requires_file);
 complete_location(13);assert(s_page==1&&s_menu.selected==6&&!s_refresh_files);
 assert(!strcmp(s_cursors[1],"Item_0007.rfid"));
 assert(s_view==RFID_VIEW_FILES&&s_files.count==8&&!strcmp(s_files.names[5],"Item_0013.rfid"));
 choose(6);assert(last_request.operation==RFID_OPERATION_LOAD&&!strcmp(last_request.name,"Item_0013.rfid"));
 complete_load();choose(RECORD_EDIT_INDEX);enter_text("0102030405");answer(true);
 complete(false);key(INPUT_BTN_BACK);
 assert(last_request.operation==RFID_OPERATION_LOCATE&&s_requires_file);
 fixture_status.files.is_folder[5]=true;complete_location(13);
 assert(s_status.stage==RFID_STAGE_FAILED&&has_text(s_screen,"Entry not found")&&s_refresh_files);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Library changed"));
 key(INPUT_BTN_BACK);assert(!*last_request.folder&&!strcmp(last_request.name,"First.rfid"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Lab");fixture_status.files.is_folder[0]=true;
 complete(false);key(INPUT_BTN_OK);assert(!s_depth&&s_page==1&&!strcmp(s_cursors[1],"First.rfid"));
 choose(3);enter_text("Lab");
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Lab");fixture_status.files.is_folder[0]=true;
 complete(false);assert(!s_cursors&&s_page==0&&s_menu.selected==0&&!*s_folder);
 choose(2);enter_text("Item_0001.rfid");before=requests;ui_rfid_menu_stop();ui_rfid_menu_open();
 find_submit("Lab",session);tick(s_timer);assert(requests==before&&!s_cursors&&!s_depth);
 assert(!fixture_status.ticket&&fixture_status.active&&!s_ticket&&!s_is_job_active);
 fixture_status.stage=RFID_STAGE_CANCELLED;fixture_status.active=false;
 tick(s_timer);assert(!s_has_completed&&s_view==RFID_VIEW_HOME);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
static void check_parent_history(unsigned wide,unsigned palette){
 ui_rfid_menu_open();choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;fixture_status.files.has_more=true;
 strcpy(fixture_status.files.names[0],"First.rfid");
 complete(false);key(INPUT_BTN_OK);choose(1);
 assert(!strcmp(last_request.name,"First.rfid"));
 fixture_status.files.count=2;
 strcpy(fixture_status.files.names[0],"Other.rfid");
 strcpy(fixture_status.files.names[1],"Records");fixture_status.files.is_folder[1]=true;
 complete(false);key(INPUT_BTN_OK);assert(s_page==1&&s_cursors);
 choose(1);assert(!strcmp(last_request.folder,"Records")&&!*last_request.name);
 fixture_status.files.count=1;fixture_status.files.has_more=true;
 strcpy(fixture_status.files.names[0],"A.rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(!s_page&&!s_cursors&&s_depth==1&&s_parents[0].cursors);
 choose(2);assert(!strcmp(last_request.name,"A.rfid"));
 fixture_status.files.count=1;
 strcpy(fixture_status.files.names[0],"Café");fixture_status.files.is_folder[0]=true;
 complete(false);key(INPUT_BTN_OK);choose(1);
 assert(!strcmp(last_request.folder,"Records/Café"));
 complete(false);key(INPUT_BTN_OK);assert(s_depth==2&&s_parents[1].cursors&&!s_cursors);
 key(INPUT_BTN_BACK);
 assert(!strcmp(last_request.name,"A.rfid")&&!strcmp(last_request.folder,"Records"));
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;
 tick(s_timer);key(INPUT_BTN_OK);
 assert(s_depth==2&&!strcmp(s_folder,"Records/Café")&&!s_page&&!s_cursors);
 choose(0);assert(!strcmp(last_request.name,"A.rfid"));
 fixture_status.files.count=2;
 strcpy(fixture_status.files.names[0],"B.rfid");
 strcpy(fixture_status.files.names[1],"Café");fixture_status.files.is_folder[1]=true;
 complete(false);key(INPUT_BTN_OK);
 assert(s_depth==1&&!strcmp(s_folder,"Records")&&s_page==1&&s_cursors);
 assert(s_menu.selected==2&&has_text(s_menu.items[2],"Café"));
 snapshot("rfid-parent-restored",wide,palette);
 key(INPUT_BTN_BACK);assert(!*last_request.folder&&!strcmp(last_request.name,"First.rfid"));
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Other.rfid");
 complete(false);key(INPUT_BTN_OK);
 assert(!s_depth&&s_page==1&&s_menu.selected==0&&s_cursors);
 choose(1);assert(!*last_request.name);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"First.rfid");
 complete(false);key(INPUT_BTN_OK);assert(!s_page&&!s_cursors);
 choose(0);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
 fixture_status.error=ESP_ERR_NOT_FOUND;tick(s_timer);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_HOME && s_menu.selected==HOME_SAVED_INDEX && !s_ticket);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}

static void check_invalid_delivery(void){
 ui_rfid_menu_open();choose(HOME_SAVED_INDEX);
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"Test.rfid");
 complete(false);key(INPUT_BTN_OK);
 for(int mode=0;mode<5;mode++){
  unsigned before=stops;
  choose(0);assert(last_request.operation==RFID_OPERATION_LOAD);
  fixture_status.stage=RFID_STAGE_DONE;fixture_status.active=false;
  fixture_status.has_record=mode!=0;
  fixture_status.record=(rfid_protocol_record_t){.protocol=RFID_PROTOCOL_EM4100,.length=5};
  if(mode==1)fixture_status.record.protocol=RFID_PROTOCOL_AUTO;
  if(mode==2)fixture_status.record.length=RFID_PROTOCOL_DATA_MAX+1;
  if(mode==3)fixture_status.cleanup_error=ESP_FAIL;
  if(mode==4)fixture_status.active=true;
  tick(s_timer);settle();
  assert(stops==before+(mode==4));
  if(mode==4)assert(!fixture_status.ticket);
  assert(s_view==RFID_VIEW_JOB&&!s_has_file&&!*s_name&&s_status.stage==RFID_STAGE_FAILED);
  assert(has_text(s_screen,"Invalid RFID file")&&!s_is_return_pending&&!s_can_inspect_file);
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&s_files.count==1);
 }
 assert(fixture_status.active&&!fixture_status.ticket);
 unsigned started=requests;
 choose(0);assert(requests==started&&s_view==RFID_VIEW_FILES&&!s_has_file);
 fixture_status.active=false;
 choose(0);complete_load();key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_HOME&&!s_has_file&&!*s_name&&!s_has_page&&!s_files.count);
 choose(0);choose(1);assert(last_request.operation==RFID_OPERATION_READ);
 complete(false);settle();
 assert(s_view==RFID_VIEW_JOB&&s_status.stage==RFID_STAGE_FAILED&&!s_retry_button.obj);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_READ);
 menu_component_select(&s_menu,0);key(INPUT_BTN_RIGHT);choose(1);
 assert(last_request.protocol==RFID_PROTOCOL_EM4100);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_DONE;fixture_status.has_record=true;
 fixture_status.record=(rfid_protocol_record_t){.protocol=1,.length=5};
 tick(s_timer);assert(s_view==RFID_VIEW_JOB&&s_status.stage==RFID_STAGE_FAILED&&!s_retry_button.obj);
 key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_READ);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}

static void deep_history(void){
 ui_rfid_menu_open();choose(HOME_SAVED_INDEX);
 for(unsigned level=0;level<FOLDER_DEPTH_LIMIT;level++){
  fixture_status.files.count=1;fixture_status.files.has_more=true;
  strcpy(fixture_status.files.names[0],"A.rfid");
  complete(false);finish_job();activate(level?2:1);
  assert(!strcmp(last_request.name,"A.rfid"));
  fixture_status.files.count=1;fixture_status.files.is_folder[0]=true;
  strcpy(fixture_status.files.names[0],"B");
  complete(false);finish_job();activate(level?1:0);
  assert(strlen(last_request.folder)==level*2+1);
 }
 fixture_status.files.count=1;strcpy(fixture_status.files.names[0],"A.rfid");
 complete(false);finish_job();
 assert(strlen(s_folder)==63&&s_depth==FOLDER_DEPTH_LIMIT);
 for(unsigned i=0;i<s_depth;i++)assert(s_parents[i].page==1&&s_parents[i].cursors);
 unsigned count=requests;
 char too_long[68];snprintf(too_long,sizeof(too_long),"%s/X",s_folder);
 assert(!list_folder(too_long,0)&&requests==count);
 activate(1);assert(last_request.operation==RFID_OPERATION_LOAD);
 fixture_status.stage=RFID_STAGE_STOPPING;fixture_status.cleanup_error=ESP_FAIL;
 tick(s_timer);assert(s_view==RFID_VIEW_JOB&&!s_has_file&&s_depth==FOLDER_DEPTH_LIMIT);
 fixture_status.cleanup_error=0;fixture_status.stage=RFID_STAGE_CANCELLED;
 fixture_status.active=false;tick(s_timer);assert(s_view==RFID_VIEW_JOB&&!s_has_file);
 key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_HOME&&s_menu.selected==HOME_SAVED_INDEX&&!s_depth&&!s_cursors);
 for(unsigned i=0;i<FOLDER_DEPTH_LIMIT;i++)assert(!s_parents[i].cursors);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
}

static void library_history(void){
 ui_rfid_menu_open();
 choose(1);
 for(unsigned page=0;page<512;page++){
  assert(fixture_status.active&&last_request.operation==RFID_OPERATION_LIST);
  char expected[RFID_FILE_NAME_SIZE]="";
  if(page)snprintf(expected,sizeof(expected),"Item_%04u.rfid",page*8-1);
  assert(!strcmp(last_request.name,expected));
  fixture_status.files.count=8;fixture_status.files.has_more=page!=511;
  for(unsigned i=0;i<8;i++)snprintf(fixture_status.files.names[i],64,"Item_%04u.rfid",page*8+i);
  complete(false);finish_job();
  assert(s_view==RFID_VIEW_FILES&&s_page==page);
  if(page==0||page==15){
   unsigned count=requests,notices=notifications;
   fail_history=true;activate(8);fail_history=false;
   assert(requests==count&&notifications==notices+1&&s_view==RFID_VIEW_FILES&&s_page==page);
   assert(!page?!s_cursors:!strcmp(s_cursors[page],expected));
  }
  if(page!=511)activate(8);
 }
 assert(s_menu.item_count==11&&s_cursor_capacity==512);
 unsigned count=requests;
 s_files.has_more=true;activate(8);s_files.has_more=false;
 assert(requests==count&&s_view==RFID_VIEW_FILES);
 activate(8);
 assert(last_request.operation==RFID_OPERATION_LIST&&!strcmp(last_request.name,"Item_4079.rfid"));
 complete(false);finish_job();assert(s_page==510);
 key(INPUT_BTN_BACK);
 assert(s_view==RFID_VIEW_HOME&&!s_cursors&&!s_cursor_capacity&&!s_page&&!s_has_page);
 assert(!s_files.count&&!s_depth&&s_menu.selected==HOME_SAVED_INDEX);
 key(INPUT_BTN_OK);assert(!*last_request.name&&!*last_request.folder);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;
 tick(s_timer);key(INPUT_BTN_OK);
 assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Library unavailable"));
 ui_rfid_menu_stop();assert(!s_cursors&&!s_cursor_capacity);lv_obj_delete(s_screen);
}

static void check_screen_theme(void) {
 assert(s_screen&&s_menu.footer&&inter_font&&header_poll_timer&&s_lbl_time);
 assert(!strcmp(lv_label_get_text(s_lbl_time),"12:30"));
 assert(lv_color_eq(lv_obj_get_style_text_color(s_lbl_time,0),current_theme.text_main));
 assert(lv_color_eq(lv_obj_get_style_text_color(s_screen,0),current_theme.text_main));
 assert(lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_parent(s_lbl_time),0),current_theme.bg_primary));
 assert(lv_color_eq(lv_obj_get_style_text_color(card_img_ref,0),current_theme.icon_info));
 assert(lv_image_get_src(wifi_img)==&wifi_icon_3_asset&&lv_image_get_src(battery_img)==&battery_4_asset);
 inside(s_lbl_time,s_screen);inside(card_img_ref,s_screen);inside(battery_img,s_screen);
 assert(lv_color_eq(lv_obj_get_style_bg_color(s_screen,0),current_theme.screen_base));
 assert(lv_color_eq(lv_obj_get_style_bg_color(s_menu.footer,0),current_theme.screen_base));
 inside(s_menu.footer,s_screen);
}
static void check_home_theme(unsigned selected){
 assert(s_view==RFID_VIEW_HOME&&s_menu.selected==selected&&s_menu.item_count==4);
 check_screen_theme();
 for(unsigned i=0;i<s_menu.item_count;i++){
  lv_obj_t *item=s_menu.items[i];
  lv_obj_t *label=lv_obj_get_child_by_type(item,0,&lv_label_class);
  lv_color_t border=i==selected?current_theme.border_selected:current_theme.border_accent;
  assert(label&&lv_color_eq(lv_obj_get_style_text_color(label,0),current_theme.text_main));
  assert(lv_color_eq(lv_obj_get_style_bg_color(item,0),current_theme.bg_item_top));
  assert(lv_color_eq(lv_obj_get_style_border_color(item,0),border));
 }
}
static void check_card_theme(void){
 check_screen_theme();
 assert(s_view==RFID_VIEW_JOB&&test_card&&lv_obj_get_parent(s_job_detail)==test_card);
 assert(lv_color_eq(lv_obj_get_style_bg_color(test_card,0),current_theme.bg_item_top));
 assert(lv_color_eq(lv_obj_get_style_border_color(test_card,0),current_theme.border_accent));
 assert(lv_color_eq(lv_obj_get_style_text_color(s_job_title,0),current_theme.text_main));
 assert(lv_color_eq(lv_obj_get_style_text_color(s_job_protocol,0),current_theme.border_accent));
 assert(lv_color_eq(lv_obj_get_style_text_color(s_job_detail,0),current_theme.text_secondary));
 inside(s_job_detail,test_card);
}
static void load_flash_palette(unsigned palette){
 unsigned prior=unloads,dirs=asset_dirs;
 strcpy(g_config_screen.theme,palette?"cyber_blue":"default");
 ui_theme_load_from_sd();
 assert(unloads==prior+1&&asset_dirs==dirs);
 assert(lv_color_eq(current_theme.screen_base,lv_color_black()));
 assert(lv_color_eq(current_theme.bg_primary,lv_color_black()));
 assert(lv_color_eq(current_theme.border_accent,lv_color_hex(palette?0x00D9FF:0x834EC6)));
 assert(lv_color_eq(current_theme.border_selected,lv_color_hex(palette?0x4DE5FF:0x00E676)));
}
static void check_theme_change(unsigned wide){
 const char *theme=wide?"Amber":"Mint";
 unsigned count=requests,before=stops,saves=theme_saves,infos=theme_infos;
 lv_timer_t *header_timer=header_poll_timer;
 choose(3);choose(EXTRA_FIELD);
 assert(requests==count+1&&s_is_job_active&&s_ticket==fixture_status.ticket);
 save_result=wide?ESP_FAIL:ESP_OK;
 uint8_t reply[5];uint16_t length;
 assert(host_theme_handle(SPI_ID_SYSTEM_SET_THEME,(const uint8_t *)theme,strlen(theme),
                          reply,sizeof(reply),&length)==SPI_STATUS_OK);
 assert(length==4&&s_is_job_active&&theme_saves==saves&&stops==before);
 uint8_t ticket[4];memcpy(ticket,reply,sizeof(ticket));
 assert(host_theme_handle(SPI_ID_SYSTEM_THEME_STATUS,ticket,sizeof(ticket),reply,sizeof(reply),
                          &length)==SPI_STATUS_OK&&length==5&&reply[0]==1);
 assert(host_theme_handle(SPI_ID_SYSTEM_SET_THEME,(const uint8_t *)"default",7,reply,
                          sizeof(reply),&length)==SPI_STATUS_BUSY);
 settle();
 assert(host_theme_handle(SPI_ID_SYSTEM_THEME_STATUS,ticket,sizeof(ticket),reply,sizeof(reply),
                          &length)==SPI_STATUS_OK&&length==5&&!reply[0]);
 int32_t error;memcpy(&error,reply+1,sizeof(error));assert(error==save_result);
 assert(!strcmp(g_config_screen.theme,theme)&&theme_saves==saves+1&&theme_infos==infos+!wide);
 assert(lv_color_eq(current_theme.border_accent,lv_color_hex(wide?0xFFB547:0x43EEBB)));
 assert(header_poll_timer==header_timer&&s_is_open&&s_timer&&!s_ticket&&!s_is_job_active);
 assert(stops==before+1&&fixture_status.active&&!fixture_status.ticket);
 check_home_theme(0);
 fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;
 lv_tick_inc(STATUS_POLL_MS);settle();
 assert(!s_has_completed&&s_view==RFID_VIEW_HOME&&requests==count+1&&stops==before+1);
 save_result=ESP_OK;
}
static void check_archive_files(unsigned wide,unsigned palette){
 unsigned attempts=prepare_calls;
 destination=-1;
 assert(!ui_rfid_menu_open_file("Lab/ASSETS","Archive.rfid",true)&&destination==-1);
 for(unsigned step=0;step<5;step++){
  unsigned initial=requests;
  char entry[RFID_FILE_NAME_SIZE]="Archive.rfid";
  bool raw=step==2||step==3;
  if(raw)strcpy(entry,"Sample.ask.raw");
  source_name=entry;destination=-1;reject_request=step==1;fail_timer=step==4;
  assert(ui_rfid_menu_open_file("Lab/Box",entry,true)&&s_from_files&&s_is_archive&&!entry[0]);
  source_name=NULL;reject_request=fail_timer=false;
  assert(!s_is_file_launch&&!s_prepare_ticket&&prepare_calls==attempts&&!s_has_file);
  assert(s_view==RFID_VIEW_JOB&&!s_is_raw_browser);
  if(step==1||step==4){
   assert(requests==initial&&!s_ticket&&!s_is_job_active&&s_has_completed);
   assert(s_status.operation==RFID_OPERATION_FILE_INFO&&s_status.stage==RFID_STAGE_FAILED);
   assert(has_text(s_screen,step==1?"RFID busy":"Not enough memory")&&!s_can_inspect_file);
  }else{
   assert(requests==initial+1&&last_request.is_archive&&!strcmp(last_request.folder,"Lab/Box"));
   assert(last_request.operation==(raw?RFID_OPERATION_RAW_ANALYZE:RFID_OPERATION_FILE_INFO));
   if(step==2){
    fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=ESP_ERR_INVALID_RESPONSE;tick(s_timer);
    assert(s_can_inspect_file);key(INPUT_BTN_LEFT);
    assert(requests==initial+2&&last_request.is_archive&&!s_can_inspect_file);
    assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.name,"Sample.ask.raw"));
    strcpy(fixture_status.report,"Header  Malformed\nSize  3 bytes\nIssue  Short header\nOffset  3 bytes");
   }else if(step==3)strcpy(fixture_status.report,"Pairs  2\nWarnings  0");
   else strcpy(fixture_status.report,"RFID  Indala26\nLegacy I40134 converted\nSize  74 bytes\nModified\n"
        "2026-12-23 00:00:00\nVersion  1\nStored  4 bytes");
   complete(false);key(INPUT_BTN_OK);settle();
   assert(s_view==RFID_VIEW_REPORT&&!s_has_file&&has_text(s_screen,RFID_FILE_ARCHIVE_DIRECTORY));
   assert(!strcmp(s_pending_folder,"Lab/Box")&&!strcmp(last_request.folder,"Lab/Box"));
   assert(!strcmp(s_pending_name,raw?"Sample.ask.raw":"Archive.rfid"));
   if(raw)snapshot(step==2?"rfid-archive-header":"rfid-archive-raw",wide,palette);
   assert(has_text(s_screen,raw?"Lab/Box/Sample.ask.raw":"Lab/Box/Archive.rfid"));
   assert(has_text(s_screen,"Read only")&&!has_text(s_screen,"Delete saved file"));
   assert(has_text(s_screen,"Analyze ASK + PSK")==raw);
   if(step==3){
    lv_obj_send_event(s_menu.items[2],LV_EVENT_CLICKED,NULL);settle();
    assert(requests==initial+2&&last_request.is_archive&&last_request.operation==RFID_OPERATION_RAW_PAIR);
    assert(!strcmp(last_request.folder,"Lab/Box")&&!strcmp(last_request.name,"Sample.ask.raw"));
    assert(s_view==RFID_VIEW_JOB&&s_is_job_active);
    for(unsigned part=1;part<=2;part++){
     fixture_status.raw=(rfid_file_raw_progress_t){.part=part,.size=65536/part,.offset=16384/part};
     tick(s_timer);settle();
     assert(has_text(s_screen,part==1?"ASK  1/2":"PSK  2/2"));
     assert(has_text(s_screen,part==1?"25% checked\n16384 / 65536 bytes":"25% checked\n8192 / 32768 bytes"));
     inside(s_job_detail,lv_obj_get_parent(s_job_detail));
     if(part==2)snapshot("rfid-pair-progress",wide,palette);
    }
    strcpy(fixture_status.report,"ASK (.ask.raw)\nCarrier  125000 Hz\nDuty  50.0%\nBlocks  2\nPairs  4\n"
       "Warnings  2\nValid high  4 us\nValid total  8 us\nHigh share  50.0%\n"
       "PSK (.psk.raw)\nCarrier  62500 Hz\nDuty  25.0%\nBlocks  3\nPairs  6\nWarnings  0\n"
       "Valid high  9 us\nValid total  36 us\nHigh share  25.0%");
    complete(false);key(INPUT_BTN_OK);settle();
    assert(s_menu.item_count==20&&!has_text(s_screen,"Analyze ASK + PSK"));
    assert(has_text(s_screen,"Lab/Box/Sample.ask.raw")&&has_text(s_screen,RFID_FILE_ARCHIVE_DIRECTORY));
    snapshot("rfid-pair-first",wide,palette);
    for(int index=0;index<20;index++){
     menu_component_select(&s_menu,index);settle();
     if(index==2)check_report_row(index,"ASK (.ask.raw)");
     if(index==11){
      check_report_row(index,"PSK (.psk.raw)");snapshot("rfid-pair-second",wide,palette);
     }
     if(index==19)check_report_row(index,"High share  25.0%");
    }
    snapshot("rfid-pair-last",wide,palette);
   }
   if(!step){
    snapshot("rfid-archive-files",wide,palette);
    menu_component_select(&s_menu,8);settle();check_report_row(8,"Stored  4 bytes");
   }
  }
  key(INPUT_BTN_BACK);assert(destination==SCREEN_FILES&&!s_is_open&&!s_timer);
  if(s_screen)lv_obj_delete(s_screen);
 }
}
static void check_sd_themes(lv_display_t *display){
 for(unsigned wide=0;wide<2;wide++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  for(unsigned profile=0;profile<2;profile++){
   unsigned prior=unloads,dirs=asset_dirs,count=requests,before=stops;
   assert(!s_screen&&!s_timer&&!fixture_status.active);
   strcpy(g_config_screen.theme,profile?"Mint":"Amber");
   ui_theme_load_from_sd();
   assert(unloads==prior+1&&asset_dirs==dirs+4);
   assert(lv_color_eq(current_theme.screen_base,lv_color_black()));
   assert(lv_color_eq(current_theme.bg_primary,lv_color_black()));
   assert(lv_color_eq(current_theme.bg_item_top,lv_color_hex(profile?0x001511:0x100902)));
   assert(lv_color_eq(current_theme.border_accent,lv_color_hex(profile?0x43EEBB:0xFFB547)));
   assert(lv_color_eq(current_theme.text_main,lv_color_hex(profile?0xFFFFFF:0xFFFDF0)));
   assert(lv_color_eq(current_theme.text_secondary,lv_color_hex(profile?0xA0A0A0:0xF1CBAB)));
   assert(lv_color_eq(current_theme.icon_info,current_theme.text_main));
   if(profile)assert(lv_color_eq(current_theme.border_selected,
                      lv_color_mix(current_theme.text_main,current_theme.border_accent,THEME_SELECTION_MIX)));
   assert(!lv_color_eq(current_theme.border_selected,current_theme.border_accent));
   assert(lv_color_eq(current_theme.border_selected,lv_color_hex(0xFBE887))==!profile);
   assert(ui_theme_load_from_name("01234567890123456789012345678901")==ESP_ERR_INVALID_SIZE);
   assert(unloads==prior+1&&asset_dirs==dirs+4);
   ui_switch_screen(SCREEN_RFID_MENU);settle();
   check_home_theme(0);
   key(INPUT_BTN_DOWN);
   check_home_theme(1);
   snapshot("rfid-sd-home",wide,profile);
   choose(3);choose(EXTRA_FIELD);
   assert(requests==count+1&&last_request.operation==RFID_OPERATION_FIELD);
   fixture_status.stage=RFID_STAGE_READING;
   fixture_status.field=(rfid_service_field_t){.windows=1,.has_carrier=true,.measured_hz=125010,.data_edges=4};
   tick(s_timer);settle();
   assert(has_text(s_screen,"125010 Hz"));
   check_card_theme();
   snapshot("rfid-sd-field",wide,profile);
   key(INPUT_BTN_BACK);
   assert(stops==before+1&&fixture_status.stage==RFID_STAGE_STOPPING);
   fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;
   tick(s_timer);key(INPUT_BTN_BACK);
   assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_FIELD);
   choose(EXTRA_TUNE);
   menu_component_select(&s_menu,TUNE_ESTIMATED_HZ);settle();
   check_screen_theme();
   check_estimates("125000.0000","50.0000%");
   assert(lv_color_eq(lv_obj_get_style_text_color(s_menu.val_labels[TUNE_ESTIMATED_HZ],0),
                      current_theme.border_accent));
   snapshot("rfid-sd-preview",wide,profile);
   key(INPUT_BTN_BACK);
   assert(s_view==RFID_VIEW_EXTRA&&requests==count+1);
   choose(EXTRA_FIELD);
   fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
   fixture_status.error=LF_RFID_ERR_OUTPUT_HIGH;tick(s_timer);settle();
   assert(has_text(s_screen,"LF output high"));
   check_card_theme();
   snapshot("rfid-sd-error",wide,profile);
   key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
   assert(s_view==RFID_VIEW_HOME);
   choose(HOME_SAVED_INDEX);fixture_status.files.count=1;
   strcpy(fixture_status.files.names[0],"A.rfid");complete(false);key(INPUT_BTN_OK);
   choose(2);enter_text("Café.rfid");
   assert(last_request.operation==RFID_OPERATION_LOCATE);
   check_card_theme();
   fixture_status.files.count=2;fixture_status.files.position=9;
   strcpy(fixture_status.files.cursor,"A.rfid");
   strcpy(fixture_status.files.names[0],"Box");fixture_status.files.is_folder[0]=true;
   strcpy(fixture_status.files.names[1],"Café.rfid");complete(false);settle();
   assert(s_view==RFID_VIEW_FILES&&s_menu.selected==1&&s_page==1);
   check_screen_theme();check_extended(s_menu.items[1],"Café.rfid");
   for(unsigned i=0;i<2;i++){
    lv_obj_t *item=s_menu.items[i],*label=find_label(item,i?"Café.rfid":"Box");
    lv_obj_t *detail=find_label(item,i?"LF RFID record":"Folder");
    assert(label&&detail&&s_menu.is_file[i]);
    assert(lv_color_eq(lv_obj_get_style_text_color(label,0),current_theme.text_main));
    assert(lv_color_eq(lv_obj_get_style_text_color(detail,0),current_theme.text_secondary));
    assert(lv_color_eq(lv_obj_get_style_border_color(item,0),
                       i?current_theme.border_selected:current_theme.border_accent));
    assert(lv_label_get_long_mode(label)==(i?LV_LABEL_LONG_SCROLL_CIRCULAR:LV_LABEL_LONG_DOT));
    inside(item,s_menu.items_cont);
   }
   snapshot("rfid-sd-located",wide,profile);
   ui_rfid_menu_stop();lv_obj_delete(s_screen);
   assert(!s_screen&&!s_timer&&!s_cursors&&requests==count+4&&stops==before+1);
   assert(!s_lbl_time&&!bt_img_ref&&!card_img_ref&&!wifi_img&&!battery_cont&&!battery_img);
   header_poll_cb(header_poll_timer);
  }
  load_flash_palette(wide);
  ui_switch_screen(SCREEN_RFID_MENU);settle();
  check_home_theme(0);
  check_theme_change(wide);
  ui_rfid_menu_stop();lv_obj_delete(s_screen);
  load_flash_palette(wide);
 }
}
static void check_library_setup(void){
 assert(!s_is_open&&!prepare_status.ticket&&!fixture_status.active);
 unsigned before=requests,attempts=prepare_calls,detached=prepare_detaches;
 hold_prepare=true;
 ui_switch_screen(SCREEN_RFID_MENU);
 assert(s_is_open&&s_timer&&s_prepare_ticket&&prepare_calls==attempts+1);
 assert(s_prepare_ticket==prepare_status.ticket&&!s_ticket&&!s_is_job_active);
 tick(NULL);tick(s_timer);assert(s_view==RFID_VIEW_HOME&&s_prepare_ticket&&requests==before);
 choose(1);
 assert(!strcmp(notice,"Checking microSD. Try again.")&&requests==before&&s_view==RFID_VIEW_HOME);
 prepare_status.stage=RFID_STAGE_STOPPING;prepare_status.cleanup_error=ESP_FAIL;
 unsigned prior=notifications;
 tick(s_timer);tick(s_timer);
 assert(notifications==prior+1&&strstr(notice,"release")&&s_prepare_ticket);
 prepare_status.active=false;prepare_status.stage=RFID_STAGE_DONE;prepare_status.cleanup_error=0;
 tick(s_timer);tick(s_timer);
 assert(notifications==prior+1&&requests==before&&!s_prepare_ticket&&prepare_detaches==detached+1);
 key(INPUT_BTN_BACK);assert(!s_is_open&&!s_timer);lv_obj_delete(s_screen);
 for(unsigned pass=0;pass<4;pass++){
  ui_switch_screen(SCREEN_RFID_MENU);
  assert(s_prepare_ticket&&s_view==RFID_VIEW_HOME);
  prior=notifications;
  prepare_status.active=false;
  prepare_status.stage=pass==0?RFID_STAGE_FAILED:pass==1?RFID_STAGE_CANCELLED:RFID_STAGE_DONE;
  prepare_status.error=pass==0?ESP_ERR_INVALID_STATE:ESP_OK;
  if(pass==2)prepare_status.operation=RFID_OPERATION_LIST;
  if(pass==3)prepare_status_error=ESP_ERR_NOT_FOUND;
  tick(s_timer);tick(s_timer);prepare_status_error=0;
  assert(notifications==prior+1&&!s_prepare_ticket&&!s_ticket&&requests==before);
  assert(strstr(notice,pass==0?"/sdcard/rfid":pass==1?"cancelled":"unconfirmed"));
  choose(2);assert(s_view==RFID_VIEW_MANUAL);
  ui_rfid_menu_stop();lv_obj_delete(s_screen);
 }
 for(unsigned pass=0;pass<3;pass++){
  ui_switch_screen(SCREEN_RFID_MENU);
  detached=prepare_detaches;
  assert(s_prepare_ticket);uint32_t old=s_prepare_ticket;
  if(pass==0)key(INPUT_BTN_BACK);
  if(pass==1)ui_rfid_menu_stop();
  lv_obj_delete(s_screen);
  assert(!s_timer&&!s_is_open&&!s_prepare_ticket&&prepare_detaches==detached+1);
  tick(NULL);ui_rfid_menu_stop();
  assert(!prepare_status.ticket&&prepare_detaches==detached+1&&requests==before);
  ui_switch_screen(SCREEN_RFID_MENU);
  assert(s_prepare_ticket&&s_prepare_ticket!=old);
  ui_rfid_menu_stop();lv_obj_delete(s_screen);
 }
 hold_prepare=false;
 for(unsigned pass=0;pass<2;pass++){
  prepare_error=pass?ESP_ERR_NO_MEM:ESP_ERR_INVALID_STATE;
  prior=notifications;
  ui_switch_screen(SCREEN_RFID_MENU);prepare_error=0;
  assert(s_is_open&&!s_prepare_ticket&&notifications==prior+1&&requests==before);
  assert(strstr(notice,pass?"memory":"busy"));
  key(INPUT_BTN_BACK);lv_obj_delete(s_screen);
 }
 attempts=prepare_calls;
 fail_timer=true;ui_rfid_menu_open();fail_timer=false;
 assert(!s_timer&&!s_prepare_ticket&&prepare_calls==attempts);
 ui_rfid_menu_stop();lv_obj_delete(s_screen);
 fail_menu=true;ui_rfid_menu_open();fail_menu=false;
 assert(!s_timer&&!s_is_open&&!s_prepare_ticket&&prepare_calls==attempts);
 if(s_screen)lv_obj_delete(s_screen);
 ui_switch_screen(SCREEN_RFID_MENU);
 assert(s_prepare_ticket&&prepare_calls==attempts+1);
 choose(1);
 assert(requests==before+1&&!s_prepare_ticket&&s_ticket&&last_request.operation==RFID_OPERATION_LIST);
 complete(false);ui_rfid_menu_stop();lv_obj_delete(s_screen);
}
int main(int argc,char **argv){
 assert(argc==2&&(!strcmp(argv[1],"portrait")||!strcmp(argv[1],"landscape")));
 const unsigned wide=!strcmp(argv[1],"landscape");
 lv_init();register_header_font();lv_display_t *display=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
 #include "rfid_palettes.h"
 // Keep timer and layout ticks, then flush the archive views explicitly. Snapshots draw all states.
 lv_display_enable_invalidation(display,false);
 for(unsigned palette=0;palette<3;palette++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  if(palette==1)current_theme=light_fixture;
  else load_flash_palette(palette);
  if(!palette)check_catalog_reports();
  check_archive_files(wide,palette);
  check_library_setup();
  check_file_names(wide,palette);
  check_folders(wide,palette);
  check_search(wide,palette);
  check_archive_search(wide,palette);
  check_organization(wide,palette);
  check_archive_changes(wide,palette);
  check_favorites(wide,palette);
  check_raw_location(wide,palette);
  check_parent_history(wide,palette);
  check_locate(wide,palette);
  check_name_styles(wide,palette);
  check_read_result(wide,palette);
  check_success_return(wide,palette);
  check_name_conflict(wide,palette);
  check_protocol_picker(wide,palette);
  unsigned initial_requests=requests;
  ui_switch_screen(SCREEN_RFID_MENU);
  assert(s_is_open&&s_view==RFID_VIEW_HOME&&s_menu.item_count==4);
  assert(!s_from_files&&!s_has_file&&!s_ticket&&!s_is_job_active&&!s_has_completed);
  lv_tick_inc(REFRESH_MS*2);tick(s_timer);settle();
  assert(requests==initial_requests&&!s_ticket&&!s_hex[0]&&!s_name[0]);
  check_home_theme(0);
  snapshot("rfid-home",wide,palette);
  choose(1);
  for(unsigned i=0;i<2;i++){
    assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_LIST);
    fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=i?ESP_ERR_INVALID_SIZE:ESP_ERR_INVALID_STATE;
    tick(s_timer);settle();
    assert(has_text(s_screen,i?"Over 4096 entries":"Check /sdcard/rfid"));
    inside(s_job_detail,lv_obj_get_parent(s_job_detail));inside(s_job_button.obj,s_screen);
    snapshot(i?"rfid-list-limit":"rfid-list-failed",wide,palette);
    key(i?INPUT_BTN_OK:INPUT_BTN_BACK);
    assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Library unavailable"));
    assert(!has_text(s_screen,"No saved RFID files"));
    key(INPUT_BTN_OK);
  }
  complete(false);key(INPUT_BTN_OK);
  assert(has_text(s_screen,"No saved RFID files"));
  key(INPUT_BTN_OK);fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=ESP_FAIL;tick(s_timer);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Library unavailable"));
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
  choose(3);assert(s_view==RFID_VIEW_EXTRA&&s_menu.item_count==EXTRA_COUNT);snapshot("rfid-extra",wide,palette);
  reject_request=true;choose(EXTRA_RAW);reject_request=false;
  assert(s_view==RFID_VIEW_EXTRA&&!s_is_raw_browser);
  choose(EXTRA_RAW);
  assert(last_request.operation==RFID_OPERATION_RAW_LIST&&last_request.include_folders);
  complete(false);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"No RAW files"));
  key(INPUT_BTN_OK);
  fixture_status.files.count=1;fixture_status.files.is_folder[0]=true;
  strcpy(fixture_status.files.names[0],"Lab");complete(false);key(INPUT_BTN_OK);
  choose(0);assert(last_request.operation==RFID_OPERATION_RAW_LIST&&!strcmp(last_request.folder,"Lab"));
  fixture_status.files.count=2;
  strcpy(fixture_status.files.names[0],"A.raw");
  strcpy(fixture_status.files.names[1],"Café.ask.RAW");
  complete(false);key(INPUT_BTN_OK);settle();
  assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"Find in library"));
  choose(s_menu.item_count-2);assert(keyboard_is_open());enter_text("Café.ask.RAW");
  assert(last_request.operation==RFID_OPERATION_RAW_LOCATE&&!strcmp(last_request.folder,"Lab"));
  fixture_status.files.count=2;fixture_status.files.position=1;
  strcpy(fixture_status.files.names[0],"A.raw");
  strcpy(fixture_status.files.names[1],"Café.ask.RAW");complete(false);
  assert(s_view==RFID_VIEW_FILES&&s_is_raw_browser&&s_menu.selected==2&&!s_has_file);
  menu_component_select(&s_menu,2);settle();snapshot("rfid-raw-list",wide,palette);
  menu_component_select(&s_menu,0);key(INPUT_BTN_RIGHT);assert(s_view==RFID_VIEW_FILES);
  lv_obj_send_event(s_menu.items[2],LV_EVENT_LONG_PRESSED,NULL);settle();
  assert(s_view==RFID_VIEW_PATH&&s_path_origin==RFID_VIEW_FILES);choose(PATH_INFO);
  assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.folder,"Lab"));
  assert(!strcmp(last_request.name,"Café.ask.RAW")&&!last_request.record.length);
  strcpy(fixture_status.report,"Header  RAW v1\nSize  3476 bytes\nModified\n2026-12-22 08:10:12\n"
       "Carrier  125000 Hz\nDuty  50.0%\nBlock limit  2048 bytes\nBody  Not checked");
  complete(false);key(INPUT_BTN_OK);settle();
  assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==10&&has_text(s_screen,"Lab/Café.ask.RAW"));
  assert(has_text(s_menu.items[1],"Analyze ASK + PSK"));
  assert(has_text(s_screen,"Size  3476 bytes")&&!s_has_file);
  snapshot("rfid-file-info",wide,palette);
  menu_component_select(&s_menu,5);settle();check_report_row(5,"2026-12-22 08:10:12");
  menu_component_select(&s_menu,9);settle();check_report_row(9,"Body  Not checked");
  snapshot("rfid-header-info",wide,palette);
  reject_request=true;choose(1);reject_request=false;
  assert(s_view==RFID_VIEW_REPORT&&!s_is_job_active&&!strcmp(notice,"RFID busy"));
  choose(1);
  assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_RAW_PAIR&&!last_request.is_archive);
  assert(!strcmp(last_request.folder,"Lab")&&!strcmp(last_request.name,"Café.ask.RAW"));
  fixture_status.raw=(rfid_file_raw_progress_t){.part=RFID_RAW_PART_PSK,.size=3,.offset=3,
                                                .issue=RFID_RAW_ISSUE_SHORT_HEADER};
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=ESP_ERR_INVALID_RESPONSE;tick(s_timer);settle();
  assert(has_text(s_screen,"PSK  2/2")&&has_text(s_screen,"Short header\nOffset 3 bytes")&&s_can_inspect_file);
  snapshot("rfid-pair-failed",wide,palette);
  key(INPUT_BTN_LEFT);
  assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.folder,"Lab"));
  assert(!strcmp(last_request.name,"Café.psk.raw")&&!last_request.is_archive);
  strcpy(fixture_status.report,"Header  Malformed\nSize  3 bytes\nIssue  Short header\nOffset  3 bytes");
  complete(false);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,"Lab/Café.psk.raw"));
  choose(1);
  assert(last_request.operation==RFID_OPERATION_RAW_PAIR&&!strcmp(last_request.name,"Café.psk.raw"));
  key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;tick(s_timer);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_PATH);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2);
  key(INPUT_BTN_RIGHT);choose(PATH_INFO);key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;tick(s_timer);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_PATH);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2&&!s_has_file);
  lv_obj_send_event(s_menu.items[2],LV_EVENT_CLICKED,NULL);settle();
  assert(last_request.operation==RFID_OPERATION_RAW_ANALYZE&&!strcmp(last_request.folder,"Lab"));
  assert(!strcmp(last_request.name,"Café.ask.RAW")&&!last_request.record.length);
  fixture_status.raw=(rfid_file_raw_progress_t){.size=4194304,.offset=3145728};
  tick(s_timer);settle();
  assert(has_text(s_screen,"Checking file")&&has_text(s_screen,"75% checked\n3145728 / 4194304 bytes"));
  inside(s_job_detail,lv_obj_get_parent(s_job_detail));snapshot("rfid-raw-progress",wide,palette);
  strcpy(fixture_status.report,"Carrier  125000 Hz\nDuty  50.0%\nBlocks  2\nPairs  4\nWarnings  2\n"
                               "Valid high  4 us\nValid total  8 us\nHigh share  50.0%");
  complete(false);key(INPUT_BTN_OK);settle();
  assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==10&&has_text(s_screen,"Lab/Café.ask.RAW"));
  snapshot("rfid-raw-report",wide,palette);
  menu_component_select(&s_menu,9);settle();check_report_row(9,"High share  50.0%");
  snapshot("rfid-raw-end",wide,palette);
  choose(1);assert(last_request.operation==RFID_OPERATION_RAW_PAIR);
  fixture_status.raw.part=RFID_RAW_PART_PSK;fixture_status.active=false;
  fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_NOT_FOUND;
  tick(s_timer);settle();
  assert(has_text(s_screen,"Missing .psk.raw")&&!s_can_inspect_file);
  snapshot("rfid-pair-missing",wide,palette);
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2);
  choose(2);fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=ESP_ERR_INVALID_RESPONSE;tick(s_timer);settle();
  assert(has_text(s_screen,"Invalid RAW file"));snapshot("rfid-raw-error",wide,palette);
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2);
  choose(2);fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.raw=(rfid_file_raw_progress_t){.size=4194304,.offset=4194304,
    .issue=RFID_RAW_ISSUE_SHORT_LENGTH};
  fixture_status.error=ESP_ERR_INVALID_RESPONSE;tick(s_timer);settle();
  assert(has_text(s_screen,"Short block header\nOffset 4194304 bytes")&&s_can_inspect_file);
  inside(s_job_detail,lv_obj_get_parent(s_job_detail));snapshot("rfid-raw-offset",wide,palette);
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2);
  choose(2);key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;tick(s_timer);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_FILES&&s_menu.selected==2);
  key(INPUT_BTN_BACK);assert(last_request.operation==RFID_OPERATION_RAW_LIST&&!*last_request.folder);
  fixture_status.files.count=1;fixture_status.files.is_folder[0]=true;
  strcpy(fixture_status.files.names[0],"Lab");complete(false);key(INPUT_BTN_OK);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_RAW&&!s_is_raw_browser&&!s_files.count);
  menu_component_select(&s_menu,EXTRA_CONFIG);settle();
  assert(has_text(s_menu.items[EXTRA_CONFIG],"Read EM4305 config"));
  snapshot("rfid-extra-config",wide,palette);
  lv_obj_send_event(s_menu.items[EXTRA_CONFIG],LV_EVENT_CLICKED,NULL);settle();
  assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_CONFIG);
  assert(!last_request.record.length&&!last_request.name[0]&&!last_request.timeout_ms);
  assert(last_request.protocol==RFID_PROTOCOL_AUTO&&last_request.target==RFID_PROGRAM_EM4305);
  complete(false);key(INPUT_BTN_OK);check_report_row(0,"EM4305  Word 4");
  snapshot("rfid-config",wide,palette);
  menu_component_select(&s_menu,10);settle();check_report_row(10,"No writes issued");
  snapshot("rfid-config-end",wide,palette);
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_CONFIG);
  for(int fault=0;fault<2;fault++){
    choose(EXTRA_CONFIG);fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=fault?ESP_ERR_TIMEOUT:ESP_ERR_INVALID_RESPONSE;tick(s_timer);
    assert(has_text(s_screen,fault?"No reply in time":"No verified reply"));
    if(!fault)snapshot("rfid-config-error",wide,palette);
    key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_CONFIG);
  }
  choose(EXTRA_CONFIG);key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_CANCELLED;tick(s_timer);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==EXTRA_CONFIG);
  check_measurements(wide,palette);
  for(int mode=0;mode<2;mode++){
    int action=mode?EXTRA_SAVE_PSK:EXTRA_SAVE_ASK;
    choose(action);enter_text("Café");
    unsigned before=requests;
    fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=RFID_FILE_ERR_REPORT_IN_USE;
    tick(s_timer);lv_tick_inc(2000);tick(s_timer);settle();
    assert(has_text(s_screen,"Name already in use")&&has_text(s_screen,"Edit name"));
    assert(s_view==RFID_VIEW_JOB&&requests==before);
    if(!mode){
      snapshot("rfid-signal-conflict",wide,palette);
      key(INPUT_BTN_OK);
    }else{
      lv_obj_send_event(s_job_button.obj,LV_EVENT_CLICKED,NULL);settle();
    }
    assert(keyboard_is_open()&&requests==before&&!strcmp(lv_textarea_get_text(s_text),"Café"));
    assert(s_view==RFID_VIEW_EXTRA&&s_menu.selected==action);
    check_extended(s_text,"Café");
    if(!mode)snapshot("rfid-signal-rename",wide,palette);
    enter_text("New");
    assert(requests==before+1&&!strcmp(last_request.name,"New.txt"));
    assert(last_request.protocol==(mode?RFID_PROTOCOL_PSK:RFID_PROTOCOL_ASK));
    fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=RFID_FILE_ERR_REPORT_IN_USE;tick(s_timer);key(INPUT_BTN_BACK);
    assert(!keyboard_is_open()&&s_view==RFID_VIEW_EXTRA&&requests==before+1);
    choose(action);enter_text("New");
    fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
    fixture_status.error=mode?LF_RFID_ERR_OUTPUT_HIGH:ESP_ERR_INVALID_STATE;tick(s_timer);
    assert(!has_text(s_screen,"Edit name"));
    assert(has_text(s_screen,mode?"LF output high\nCheck GPIO2 and GPIO11":"Check LF and microSD"));
    key(INPUT_BTN_OK);
    assert(s_view==RFID_VIEW_EXTRA&&!keyboard_is_open()&&requests==before+2);
  }
  for(int i=0;i<6;i++){
    choose(i);
    if(i>=4){enter_text("Sample");}
    assert(last_request.protocol==(i%2?RFID_PROTOCOL_PSK:RFID_PROTOCOL_ASK));
    if(i<2){
      assert(last_request.operation==RFID_OPERATION_READ);complete(true);key(INPUT_BTN_BACK);
      assert(msgbox_is_open());answer(false);
      assert(is_read_result());key(INPUT_BTN_RIGHT);
      assert(s_view==RFID_VIEW_RECORD);
      choose(RECORD_FILE_OR_RETRY_INDEX);assert(msgbox_is_open());answer(false);
      assert(s_view==RFID_VIEW_RECORD);choose(RECORD_FILE_OR_RETRY_INDEX);answer(true);
      assert(s_view==RFID_VIEW_JOB&&last_request.protocol==(i?RFID_PROTOCOL_PSK:RFID_PROTOCOL_ASK));
      complete(true);key(INPUT_BTN_OK);key(INPUT_BTN_BACK);assert(is_read_result());
      key(INPUT_BTN_BACK);assert(msgbox_is_open());answer(true);
      assert(s_view==RFID_VIEW_HOME&&s_menu.selected==3);choose(3);
    }else{
      assert(last_request.operation==RFID_OPERATION_SIGNAL&&last_request.timeout_ms==2000);
      assert(!strcmp(last_request.name,i>=4?"Sample.txt":""));
      snprintf(fixture_status.report,sizeof(fixture_status.report),"Signal  %s\nWindow  2000 ms\nPulses  400\nHigh  200\nLow  200\nMin  16 us\nMean  32 us\nMax  64 us"
             "\nObserved  12800 us\nHigh time  50.0%%\nHigh mean  32 us\nLow mean  32 us\nWidth distribution\n<128 us  400\n128-511 us  0\n>=512 us  0",i%2?"PSK":"ASK");
      complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==16);
      if(i==2)snapshot("rfid-signal",wide,palette);
      menu_component_select(&s_menu,15);settle();check_report_row(15,">=512 us  0");
      if(i==2)snapshot("rfid-signal-end",wide,palette);
      key(INPUT_BTN_BACK);
    }
    assert(s_view==RFID_VIEW_EXTRA);
  }
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
  choose(0);assert(s_view==RFID_VIEW_READ);key(INPUT_BTN_RIGHT);assert(s_read_protocol==0);key(INPUT_BTN_LEFT);assert(s_read_protocol==RFID_PROTOCOL_AUTO);
  choose(1);assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_READ);fixture_status.stage=RFID_STAGE_READING;fixture_status.pulses=123456;tick(s_timer);
  assert(strstr(lv_label_get_text(s_job_detail),"123456"));lv_obj_update_layout(s_screen);inside(s_job_title,lv_obj_get_parent(s_job_title));inside(s_job_protocol,lv_obj_get_parent(s_job_protocol));inside(s_job_detail,lv_obj_get_parent(s_job_detail));inside(s_job_button.obj,s_screen);snapshot("rfid-reading",wide,palette);
  fixture_status.read_flags=RFID_READ_ASK|RFID_READ_AUTO|RFID_READ_SIGNAL;tick(s_timer);
  assert(has_text(s_screen,"ASK  1/2")&&has_text(s_screen,"Signal detected"));
  fixture_status.read_flags=RFID_READ_PSK|RFID_READ_AUTO|RFID_READ_CANDIDATE;tick(s_timer);settle();
  assert(has_text(s_screen,"PSK  2/2")&&has_text(s_screen,"Confirming"));
  snapshot("rfid-confirming",wide,palette);
  unsigned before=stops;key(INPUT_BTN_BACK);assert(stops==before+1&&s_view==RFID_VIEW_JOB);
  fixture_status.cleanup_error=ESP_FAIL;tick(s_timer);assert(s_is_job_active);key(INPUT_BTN_OK);assert(stops==before+2);
  fixture_status.cleanup_error=0;complete(true);choose(3);assert(s_view==RFID_VIEW_RECORD);snapshot("rfid-record",wide,palette);
  choose(3);assert(s_view==RFID_VIEW_WRITE);choose(1);assert(msgbox_is_open());answer(false);assert(s_view==RFID_VIEW_WRITE);
  for(unsigned fault=0;fault<12;fault++){
    choose(1);answer(true);unsigned accepted=requests;
    assert(last_request.operation==RFID_OPERATION_WRITE&&s_view==RFID_VIEW_JOB);
    fixture_status.write_submitted=fault!=0&&fault!=3;
    fixture_status.has_record=fault>=2&&fault!=4;
    fixture_status.record=s_record;
    if(fault==2){
      fixture_status.record.data[0]^=0xFF;
      fixture_status.stage=RFID_STAGE_STOPPING;
      fixture_status.error=ESP_ERR_INVALID_RESPONSE;
      tick(s_timer);
      assert(!s_has_completed&&has_text(s_screen,"Waiting for release"));
    }
    fixture_status.active=false;
    fixture_status.stage=fault<3?RFID_STAGE_FAILED:RFID_STAGE_DONE;
    if(fault==0)fixture_status.error=ESP_ERR_NOT_SUPPORTED;
    if(fault==1)fixture_status.error=ESP_ERR_TIMEOUT;
    if(fault==5)fixture_status.record.length=RFID_PROTOCOL_DATA_MAX+1;
    if(fault==6)fixture_status.record.data[1]^=0xFF;
    if(fault==7)fixture_status.record.protocol=RFID_PROTOCOL_COUNT;
    if(fault==8)fixture_status.cleanup_error=ESP_FAIL;
    if(fault==9)fixture_status.operation=RFID_OPERATION_LOAD;
    if(fault==10)fixture_status.ticket++;
    if(fault==11)fixture_status.error=ESP_FAIL;
    tick(s_timer);settle();
    assert(s_has_completed&&s_status.stage==RFID_STAGE_FAILED&&!s_is_return_pending);
    assert(has_text(s_screen,fault==0?"Target unsupported":fault==1?"Write timed out":
                             fault==2?"Readback mismatch":"Write outcome unknown"));
    assert(has_text(s_screen,fault?"Tag may have changed":"No write submitted"));
    assert(!has_text(s_screen,"Readback verified")&&!memcmp(s_record.data,last_request.record.data,5));
    inside(s_job_detail,lv_obj_get_parent(s_job_detail));
    if(fault==2)snapshot("rfid-mismatch",wide,palette);
    if(fault==6)snapshot("rfid-unknown",wide,palette);
    lv_tick_inc(2000);tick(s_timer);
    assert(s_view==RFID_VIEW_JOB&&requests==accepted);
    key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_WRITE);
  }
  choose(1);answer(true);assert(last_request.operation==RFID_OPERATION_WRITE&&last_request.target==RFID_PROGRAM_EM4305);
  fixture_status.write_submitted=true;
  fixture_status.stage=RFID_STAGE_CANCELLED;fixture_status.active=false;tick(s_timer);
  assert(strstr(lv_label_get_text(s_job_protocol),"unverified"));
  assert(strstr(lv_label_get_text(s_job_detail),"may have changed"));
  lv_obj_update_layout(s_screen);inside(s_job_detail,lv_obj_get_parent(s_job_detail));
  snapshot("rfid-unverified",wide,palette);
  lv_tick_inc(2000);tick(s_timer);
  assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Tag may have changed"));
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_WRITE);
  choose(1);answer(true);
  fixture_status.write_submitted=true;complete(true);
  assert(!strcmp(lv_label_get_text(s_job_detail),"Readback verified"));
  snapshot("rfid-verified",wide,palette);
  key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_WRITE);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD);
  choose(2);assert(last_request.operation==RFID_OPERATION_EMULATE);key(INPUT_BTN_BACK);complete(false);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD);
  choose(4);enter_text("Office");assert(last_request.operation==RFID_OPERATION_SAVE&&!strcmp(last_request.name,"Office.rfid"));complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_RECORD&&s_has_file&&!strcmp(s_name,"Office.rfid"));
  choose(4);enter_text("日本");
  assert(strstr(notice,"ASCII")&&s_view==RFID_VIEW_RECORD&&!strcmp(s_name,"Office.rfid"));
  choose(4);assert(keyboard_is_open()&&!strcmp(lv_textarea_get_text(s_text),"EM4100_A5B607D8"));enter_text("FailedCopy");fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;tick(s_timer);key(INPUT_BTN_OK);assert(s_has_file&&!strcmp(s_name,"Office.rfid"));
  choose(RECORD_LAYOUT_INDEX);assert(last_request.operation==RFID_OPERATION_LAYOUT);
  complete(false);key(INPUT_BTN_OK);
  check_report_row(0,"Plan  EM4100");snapshot("rfid-layout",wide,palette);
  menu_component_select(&s_menu,s_menu.item_count-1);settle();
  check_report_row(s_menu.item_count-1,"Password  Unsupported");snapshot("rfid-layout-end",wide,palette);
  key(INPUT_BTN_BACK);assert(s_has_file&&!strcmp(s_name,"Office.rfid")&&s_menu.selected==RECORD_LAYOUT_INDEX);
  choose(5);assert(last_request.operation==RFID_OPERATION_INFO);
  assert(strstr(fixture_status.report,"EM4305  3 words")&&strstr(fixture_status.report,"Stored  40 bits"));
  complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==12);
  assert(s_menu.is_file[0]&&has_text(s_menu.items[0],"Office.rfid"));
  assert(has_text(s_menu.items[0],"EM-Micro EM4100")&&has_text(s_menu.items[1],"Family  EM-Micro"));
  unsigned info_requests=requests;
  key(INPUT_BTN_OK);assert(msgbox_is_open()&&has_text(panel,s_hex));
  msgbox_close();settle();assert(requests==info_requests&&s_view==RFID_VIEW_REPORT);
  snapshot("rfid-details",wide,palette);
  menu_component_select(&s_menu,11);settle();inside(s_menu.items[11],s_menu.items_cont);
  snapshot("rfid-details-end",wide,palette);key(INPUT_BTN_BACK);
  rfid_protocol_record_t original=s_record;
  s_record=(rfid_protocol_record_t){.protocol=RFID_PROTOCOL_FDX_B,.length=11,
      .data={0x80,0,0,0,0,0xC8,0x80,1,0x80}};
  build_view(RFID_VIEW_RECORD);menu_component_select(&s_menu,RECORD_INFO_INDEX);settle();
  assert(has_text(s_menu.items[RECORD_INFO_INDEX],"076-000000000001 BR/BRA 23.44C/74.20F"));
  lv_obj_t *item=s_menu.items[RECORD_INFO_INDEX];
  lv_obj_t *subtitle=lv_obj_get_child_by_type(item,0,&lv_label_class);
  assert(subtitle&&!s_menu.val_labels[RECORD_INFO_INDEX]);
  assert(lv_label_get_long_mode(subtitle)==LV_LABEL_LONG_SCROLL_CIRCULAR);
  inside(subtitle,item);inside(item,s_menu.items_cont);
  snapshot("rfid-record-brief",wide,palette);choose(5);
  assert(strstr(fixture_status.report,"Country  076  BR/BRA Brazil")&&strstr(fixture_status.report,"Temp  23.44 C / 74.20 F"));
  assert(strstr(fixture_status.report,"EM4305  5 words")&&strstr(fixture_status.report,"Frame  128 bits"));
  complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==20);
  assert(has_text(s_menu.items[0],"Office.rfid")&&has_text(s_menu.items[0],"ISO FDX-B"));
  assert(has_text(s_menu.items[7],"ID  076-000000000001"));
  menu_component_select(&s_menu,7);settle();
  snapshot("rfid-animal-id",wide,palette);
  menu_component_select(&s_menu,10);settle();inside(s_menu.items[10],s_menu.items_cont);
  snapshot("rfid-animal",wide,palette);
  menu_component_select(&s_menu,19);settle();inside(s_menu.items[19],s_menu.items_cont);
  snapshot("rfid-animal-layout",wide,palette);
  key(INPUT_BTN_BACK);
  s_record.data[6]=0;
  build_view(RFID_VIEW_RECORD);settle();
  assert(has_text(s_menu.items[RECORD_INFO_INDEX],"076-000000000001 BR/BRA 23.44C/74.20F?"));
  choose(RECORD_INFO_INDEX);complete(false);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_REPORT&&s_menu.item_count==20);
  menu_component_select(&s_menu,10);settle();check_report_row(10,"Temp code  23.44 C / 74.20 F");
  assert(has_text(s_menu.items[9],"Extra data  No"));
  snapshot("rfid-unmarked-temperature",wide,palette);
  key(INPUT_BTN_BACK);s_record.data[6]=0x80;
  // A long ISO country name must remain available when its row receives focus.
  s_record.data[4]=0x01;s_record.data[5]=0x73;
  choose(RECORD_INFO_INDEX);complete(false);key(INPUT_BTN_OK);
  menu_component_select(&s_menu,6);settle();
  const char *country="Country  826  GB/GBR United Kingdom of Great Britain and Northern Ireland";
  check_report_row(6,country);snapshot("rfid-long-country",wide,palette);
  key(INPUT_BTN_DOWN);key(INPUT_BTN_UP);check_report_row(6,country);
  key(INPUT_BTN_BACK);
  s_record.data[4]=0x03;s_record.data[5]=0x21;
  choose(RECORD_INFO_INDEX);complete(false);key(INPUT_BTN_OK);
  menu_component_select(&s_menu,6);settle();
  check_report_row(6,"Country  531  CW/CUW Curaçao");
  check_extended(s_menu.items[6],"Curaçao");
  snapshot("rfid-country-accents",wide,palette);
  s_record=original;key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_RECORD&&s_has_file);
  for(int i=0;i<3;i++){
    choose(RECORD_EDIT_INDEX);enter_text("AA02030405");
    assert(msgbox_is_open()&&has_text(panel,"Office.rfid"));
    if(i==0){settle();snapshot("rfid-edit-confirm",wide,palette);}
    answer(i!=0);
    if(i){
      assert(last_request.operation==RFID_OPERATION_EDIT&&!strcmp(last_request.name,"Office.rfid"));
      assert(last_request.record.data[0]==0xAA&&s_record.data[0]==1);
      if(i==1){fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;tick(s_timer);}
      else complete(false);
      key(INPUT_BTN_OK);
    }
    assert(s_view==RFID_VIEW_RECORD&&s_record.data[0]==(i==2?0xAA:1));
  }
  choose(RECORD_FILE_OR_RETRY_INDEX);enter_text("New");
  assert(last_request.operation==RFID_OPERATION_RENAME&&!strcmp(last_request.destination,"New.rfid"));
  assert(!strcmp(s_name,"Office.rfid"));complete(false);key(INPUT_BTN_OK);
  assert(!strcmp(s_name,"New.rfid"));
  choose(RECORD_DELETE_INDEX);answer(false);assert(s_view==RFID_VIEW_RECORD);
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_READ);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
  choose(1);assert(last_request.operation==RFID_OPERATION_LIST);
  assert(!strcmp(lv_label_get_text(s_job_detail),"Checking files"));
  complete(false);fixture_status.files.count=8;fixture_status.files.has_more=true;
  for(unsigned i=0;i<8;i++)snprintf(fixture_status.files.names[i],64,"long_card_filename_number_%u_in_the_library.rfid",i);
  s_has_completed=false;tick(s_timer);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_FILES&&s_menu.item_count==11);
  menu_component_select(&s_menu,7);settle();lv_obj_update_layout(s_screen);inside(s_menu.items[7],s_menu.items_cont);snapshot("rfid-files",wide,palette);
  assert(lv_obj_has_flag(s_menu.items[7],LV_OBJ_FLAG_CLICKABLE));
  lv_obj_send_event(s_menu.items[7],LV_EVENT_CLICKED,NULL);settle();
  assert(last_request.operation==RFID_OPERATION_LOAD&&!strcmp(last_request.name,s_files.names[7]));
  complete_load();assert(s_view==RFID_VIEW_RECORD&&s_has_file);
  assert(s_menu.is_file[0]&&has_text(s_menu.items[0],s_name)&&has_text(s_menu.items[0],"EM4100"));
  snapshot("rfid-saved",wide,palette);
  for(int bad=0;bad<4;bad++){
    choose(RECORD_INFO_INDEX);
    if(bad==0)fixture_status.report[0]=0;
    if(bad==1)memset(fixture_status.report,'X',sizeof(fixture_status.report));
    if(bad==2)strcpy(fixture_status.report,"Bad\x1b[0m");
    if(bad==3)strcpy(fixture_status.report,"Bad\xe2\x82");
    unsigned before=requests;
    complete(false);settle();
    assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"No valid report")&&!s_is_return_pending);
    assert(s_status.stage==RFID_STAGE_FAILED&&!s_status.report[0]&&s_has_file);
    inside(s_job_detail,lv_obj_get_parent(s_job_detail));
    if(!bad)snapshot("rfid-invalid-report",wide,palette);
    key(bad&1?INPUT_BTN_BACK:INPUT_BTN_OK);
    assert(s_view==RFID_VIEW_RECORD&&s_menu.selected==RECORD_INFO_INDEX&&requests==before);
    assert(!strcmp(s_name,s_files.names[7])&&s_record.length==5&&s_record.data[0]==1);
  }
  choose(RECORD_INFO_INDEX);complete(false);key(INPUT_BTN_OK);
  assert(s_view==RFID_VIEW_REPORT&&s_menu.is_file[0]&&has_text(s_menu.items[0],s_name));
  snapshot("rfid-file-details",wide,palette);
  lv_obj_send_event(s_menu.items[0],LV_EVENT_CLICKED,NULL);settle();
  assert(msgbox_is_open()&&has_text(panel,s_hex));
  msgbox_close();settle();key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_RECORD);
  choose(3);choose(0);answer(true);complete(true);key(INPUT_BTN_OK);key(INPUT_BTN_BACK);assert(s_has_file&&s_record_origin==RFID_VIEW_FILES);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_FILES&&s_menu.selected==7);
  reject_request=true;choose(8);assert(s_page==0&&s_view==RFID_VIEW_FILES);reject_request=false;
  choose(8);assert(s_page==0);fixture_status.stage=RFID_STAGE_FAILED;fixture_status.active=false;
  fixture_status.error=ESP_FAIL;tick(s_timer);key(INPUT_BTN_BACK);
  assert(s_page==0 && s_files.count==8 && s_menu.selected==8);
  for(int bad=0;bad<9;bad++){
    choose(8);assert(last_request.operation==RFID_OPERATION_LIST&&!s_page);
    assert(!strcmp(last_request.name,s_files.names[7]));
    fixture_status.files.count=2;
    strcpy(fixture_status.files.names[0],"x.rfid");strcpy(fixture_status.files.names[1],"y.rfid");
    if(bad==0)fixture_status.files.count=RFID_FILE_PAGE_SIZE+1;
    if(bad==1){fixture_status.files.count=0;fixture_status.files.has_more=true;}
    if(bad==2)strcpy(fixture_status.files.names[1],"x.rfid");
    if(bad==3)strcpy(fixture_status.files.names[1],"w.rfid");
    if(bad==4)memset(fixture_status.files.names[1],'z',RFID_FILE_NAME_SIZE);
    if(bad==5)strcpy(fixture_status.files.names[1],"y.txt");
    if(bad==6){
      fixture_status.files.is_folder[1]=true;strcpy(fixture_status.files.names[1],"y/Other");
    }
    if(bad==7)strcpy(fixture_status.files.names[0],last_request.name);
    if(bad==8){
      fixture_status.files.is_folder[0]=true;strcpy(fixture_status.files.names[0],"assets");
    }
    unsigned before=requests;
    complete(false);settle();
    assert(s_view==RFID_VIEW_JOB&&has_text(s_screen,"Invalid file list")&&!s_is_return_pending);
    assert(s_status.stage==RFID_STAGE_FAILED&&!s_status.files.count&&s_has_page);
    inside(s_job_detail,lv_obj_get_parent(s_job_detail));
    if(!bad)snapshot("rfid-invalid-list",wide,palette);
    key(bad&1?INPUT_BTN_BACK:INPUT_BTN_OK);
    assert(s_view==RFID_VIEW_FILES&&!s_page&&s_files.count==8&&s_menu.selected==8);
    assert(requests==before&&!strcmp(last_request.name,s_files.names[7]));
  }
  choose(8);assert(s_page==0);complete(false);key(INPUT_BTN_BACK);
  assert(s_page==1 && !s_files.count && s_menu.selected==0);
  assert(has_text(s_screen,"No files on this page"));
  choose(2);assert(last_request.operation==RFID_OPERATION_LIST&&last_request.name[0]);
  fixture_status.active=false;fixture_status.stage=RFID_STAGE_FAILED;
  fixture_status.error=ESP_ERR_INVALID_STATE;tick(s_timer);key(INPUT_BTN_BACK);
  assert(s_page==1&&s_menu.selected==2&&has_text(s_screen,"Page unavailable"));
  assert(!has_text(s_screen,"No files on this page"));
  choose(1);assert(last_request.operation==RFID_OPERATION_LIST&&!last_request.name[0]);
  fixture_status.files.count=2;strcpy(fixture_status.files.names[0],"A.rfid");strcpy(fixture_status.files.names[1],"B.rfid");
  complete(false);key(INPUT_BTN_OK);assert(s_page==0&&!s_cursors&&!s_cursor_capacity);
  choose(0);complete_load();choose(RECORD_DELETE_INDEX);
  answer(true);assert(last_request.operation==RFID_OPERATION_DELETE);
  complete(false);reject_request=true;key(INPUT_BTN_OK);reject_request=false;
  assert(s_view==RFID_VIEW_FILES && s_files.count==1 && !strcmp(s_files.names[0],"B.rfid"));
  choose(0);complete_load();choose(RECORD_DELETE_INDEX);
  assert(has_text(panel,"B.rfid"));answer(true);complete(false);key(INPUT_BTN_BACK);
  assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_LIST);
  complete(false);
  assert(s_view==RFID_VIEW_FILES&&has_text(s_screen,"No saved RFID files")&&!s_has_file);
  snapshot("rfid-empty",wide,palette);key(INPUT_BTN_OK);
  assert(last_request.operation==RFID_OPERATION_LIST&&fixture_status.active);
  complete(false);key(INPUT_BTN_OK);key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_HOME);
  choose(2);assert(s_view==RFID_VIEW_MANUAL&&!s_hex[0]);choose(1);enter_text("0102030405");choose(2);assert(s_view==RFID_VIEW_RECORD);
  choose(RECORD_EDIT_INDEX);enter_text("0A02030405");
  assert(!msgbox_is_open()&&s_record.data[0]==10);
  char stem[RFID_FILE_NAME_SIZE-sizeof(".rfid")+1];
  memset(stem,'W',sizeof(stem)-1);stem[sizeof(stem)-1]=0;
  choose(4);enter_text(stem);
  complete(false);key(INPUT_BTN_OK);assert(s_has_file&&strlen(s_name)==RFID_FILE_NAME_SIZE-1);
  choose(RECORD_DELETE_INDEX);assert(has_text(panel,s_name));snapshot("rfid-delete-confirm",wide,palette);answer(false);
  key(INPUT_BTN_BACK);assert(s_view==RFID_VIEW_MANUAL&&!s_has_file&&s_record.data[0]==10);
  choose(1);enter_text("BB02030405");choose(2);
  assert(s_view==RFID_VIEW_RECORD&&!s_has_file&&s_record.data[0]==0xBB);
  assert(!has_text(s_screen,"Delete saved file")&&!has_text(s_screen,"Rename file"));
  key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);
  reject_request=true;choose(0);unsigned old=requests;choose(1);assert(requests==old&&s_view==RFID_VIEW_READ);reject_request=false;
  assert(!strcmp(notice,"RFID busy"));
  choose(1);assert(s_is_job_active);before=stops;ui_rfid_menu_stop();assert(!s_timer&&stops==before+1);fixture_status.active=false;lv_obj_delete(s_screen);assert(!s_screen);
  check_shutdown(wide,palette);
 }
 assert(flushed_frames>=9);
 // This matrix switches between both resolutions and owns all SD theme snapshots.
 if(wide)check_sd_themes(display);
 library_history();
 check_invalid_delivery();
 deep_history();
 for(unsigned step=0;step<7;step++){
  unsigned initial=requests,attempts=prepare_calls;
  char external[RFID_FILE_NAME_SIZE]="Café.psk.RaW",folder[RFID_FILE_NAME_SIZE]="Lab/Box";
  if(step==5){
   memset(folder,'L',63);folder[63]=0;
   memset(external,'R',55);strcpy(external+55,".ask.RAW");
  }
  char path[FILE_DISPLAY_SIZE];snprintf(path,sizeof(path),"%s/%s",folder,external);
  source_name=external;destination=-1;
  reject_request=step==1;fail_timer=step==2;
  assert(ui_rfid_menu_open_file(folder,external,false)&&s_from_files&&!*external);
  source_name=NULL;reject_request=false;fail_timer=false;
  assert(!s_is_file_launch&&!s_prepare_ticket&&prepare_calls==attempts);
  assert(s_view==RFID_VIEW_JOB&&!s_has_file&&!s_is_raw_browser);
  assert(s_status.operation==RFID_OPERATION_RAW_ANALYZE);
  if(step==1||step==2){
   assert(!s_ticket&&!s_is_job_active&&s_has_completed&&requests==initial);
   assert(s_status.stage==RFID_STAGE_FAILED&&has_text(s_screen,step==1?"RFID busy":"Not enough memory"));
  }else{
   assert(requests==initial+1&&last_request.operation==RFID_OPERATION_RAW_ANALYZE);
   assert(!strcmp(last_request.name,strrchr(path,'/')+1)&&!strcmp(last_request.folder,folder));
   if(step==0||step==5){
    strcpy(fixture_status.report,"Pairs  2\nWarnings  0\nValid total  8589934590 us");
    complete(false);key(INPUT_BTN_OK);settle();
    assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,path));
    assert(!s_has_file&&has_text(s_screen,"Read only"));
    if(step==5){
     assert(strlen(path)==127);
     lv_obj_t *name=find_label(s_menu.items[0],path);
     assert(name&&lv_label_get_long_mode(name)==LV_LABEL_LONG_SCROLL_CIRCULAR);
     menu_component_select(&s_menu,4);settle();check_report_row(4,"Valid total  8589934590 us");
    }
   }else{
    if(step==6){
     fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_INVALID_RESPONSE;
    }else if(step==3){
     fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_ERR_NOT_FOUND;
    }else{
     key(INPUT_BTN_BACK);assert(fixture_status.stage==RFID_STAGE_STOPPING);
     fixture_status.stage=RFID_STAGE_CANCELLED;
    }
    fixture_status.active=false;tick(s_timer);
    if(step==3)assert(has_text(s_screen,"File not found"));
    if(step==6){
     assert(s_can_inspect_file&&has_text(s_screen,"Invalid RAW file"));
     key(INPUT_BTN_LEFT);
     assert(last_request.operation==RFID_OPERATION_FILE_INFO&&!strcmp(last_request.folder,folder));
     assert(!strcmp(last_request.name,"Café.psk.RaW"));
     strcpy(fixture_status.report,"Header  Malformed");
     complete(false);key(INPUT_BTN_OK);assert(s_view==RFID_VIEW_REPORT&&has_text(s_screen,path));
    }
   }
  }
  key(INPUT_BTN_BACK);assert(destination==SCREEN_FILES&&!s_is_open&&!s_timer);
  if(s_screen)lv_obj_delete(s_screen);
 }
 for(unsigned step=0;step<6;step++){
  unsigned initial=requests,attempts=prepare_calls;
  char external[]="Extern.rfid";source_name=external;destination=-1;
  assert(!ui_rfid_menu_open_file("","../bad.rfid",false)&&destination==-1);
  assert(!ui_rfid_menu_open_file("../",external,false)&&destination==-1);
  block_navigation=true;
  assert(!ui_rfid_menu_open_file(step==5?"Lab/B":"",external,false)&&requests==initial&&!s_is_open);
  block_navigation=false;
  reject_request=step==1;fail_timer=step==2;
  assert(ui_rfid_menu_open_file(step==5?"Lab/B":"",external,false)&&s_from_files&&!*external);
  source_name=NULL;reject_request=false;fail_timer=false;
  assert(!s_is_file_launch&&!s_prepare_ticket&&prepare_calls==attempts);
  if(step==1||step==2){
   assert(s_view==RFID_VIEW_JOB&&requests==initial&&!s_ticket&&!s_is_job_active&&s_has_completed);
   assert(s_status.stage==RFID_STAGE_FAILED&&s_status.operation==RFID_OPERATION_LOAD);
   assert(s_status.error==(step==1?ESP_ERR_INVALID_STATE:ESP_ERR_NO_MEM));
   assert(has_text(s_screen,step==1?"RFID busy":"Not enough memory"));
   assert(has_text(s_screen,"Failed")&&has_text(s_screen,"Continue"));
   tick(s_timer);assert(s_status.stage==RFID_STAGE_FAILED&&requests==initial);
   key(step==1?INPUT_BTN_BACK:INPUT_BTN_OK);
  }else{
   assert(s_view==RFID_VIEW_JOB&&last_request.operation==RFID_OPERATION_LOAD);
   assert(requests==initial+1&&!strcmp(last_request.name,"Extern.rfid"));
   if(step==0||step==5){
    complete_load();
    assert(s_view==RFID_VIEW_RECORD&&s_has_file&&!strcmp(s_name,"Extern.rfid"));
    if(step==5){
     assert(!strcmp(last_request.folder,"Lab/B"));
     choose(RECORD_DELETE_INDEX);assert(has_text(panel,"Lab/B/Extern.rfid"));answer(true);assert(last_request.operation==RFID_OPERATION_DELETE);
     complete(false);key(INPUT_BTN_OK);
    }else key(INPUT_BTN_BACK);
   }else{
    if(step==3){fixture_status.stage=RFID_STAGE_FAILED;fixture_status.error=ESP_FAIL;}
    else{key(INPUT_BTN_BACK);fixture_status.stage=RFID_STAGE_CANCELLED;}
    fixture_status.active=false;tick(s_timer);key(INPUT_BTN_OK);
   }
  }
  assert(destination==SCREEN_FILES&&!s_is_open&&!s_timer);
  if(s_screen)lv_obj_delete(s_screen);
  unsigned after_file=requests;
  ui_switch_screen(SCREEN_RFID_MENU);assert(!s_from_files&&!s_is_archive&&s_view==RFID_VIEW_HOME);
  lv_tick_inc(REFRESH_MS*2);tick(s_timer);settle();
  assert(requests==after_file&&!s_ticket&&!s_has_file&&!s_name[0]&&!s_hex[0]&&!s_can_inspect_file);
  key(INPUT_BTN_BACK);assert(destination==SCREEN_MENU);
  if(s_screen)lv_obj_delete(s_screen);
 }
 fail_timer=true;ui_rfid_menu_open();unsigned before=requests;choose(0);choose(1);assert(requests==before);key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);assert(destination==SCREEN_MENU);lv_obj_delete(s_screen);fail_timer=false;
 for(unsigned i=0;i<20;i++){ui_rfid_menu_open();ui_rfid_menu_stop();lv_obj_delete(s_screen);assert(!s_screen&&!s_timer);}
 ui_rfid_menu_open();choose(2);choose(1);keyboard_submit_cb_t stale=s_submit;void *stale_context=s_context;keyboard_close();settle();
 ui_rfid_menu_stop();ui_rfid_menu_open();choose(2);unsigned old=requests;stale("FFFFFFFFFF",stale_context);assert(!s_hex[0]&&requests==old);ui_rfid_menu_stop();lv_obj_delete(s_screen);
 for(unsigned failure=0;failure<3;failure++){
  ui_rfid_menu_open();choose(3);choose(EXTRA_TUNE);unsigned before_stop=stops;
  fail_menu=failure==0;fail_row=failure==1;choose(TUNE_ACTION);
  if(failure==2)ui_rfid_menu_stop();
  assert(!s_is_open&&!s_timer&&stops==before_stop+1);
  fail_menu=fail_row=false;fixture_status.active=false;
  if(s_screen)lv_obj_delete(s_screen);
 }
 for(unsigned fault=0;fault<5;fault++) {
  ui_rfid_menu_open();choose(0);unsigned before_stop=stops;
  fail_screen=fault==0;fail_menu=fault==1;fail_card=fault==2;fail_row=fault==3;
  fail_empty=fault==4;
  if(fault==3)build_view(RFID_VIEW_EXTRA);
  else if(fault==1||fault==4)build_view(RFID_VIEW_FILES);
  else choose(1);
  assert(!s_is_open&&!s_timer);assert(stops==before_stop+(fault==0||fault==2));
  destination=-1;key(INPUT_BTN_BACK);assert(destination==SCREEN_MENU);
  fail_screen=fail_menu=fail_card=fail_row=fail_empty=false;fixture_status.active=false;
  if(s_screen)lv_obj_delete(s_screen);
 }
 assert(!s_lbl_time&&!bt_img_ref&&!card_img_ref&&!wifi_img&&!battery_img);
 lv_display_enable_invalidation(display,true);
 lv_timer_delete(header_poll_timer);lv_binfont_destroy(inter_font);
 lv_deinit();
}
"""
# The C fixture uses raw strings; preserve normal C newline escapes.
source = WORK / "test.c"
source.write_text(NOTICE + code)
includes=[WORK, BASE, UI / "include", ROOT / "common/metadata", ROOT / "firmware_p4/components/Service/rfid/include", ROOT / "firmware_p4/components/Drivers/lf_rfid/include", UI / "screens/rfid/include"]
includes += [UI / "components" / folder / "include" for folder in ("menu_component","toggle","intensity_bar","button","file_icon","chrome","keyboard","message_box")]
includes += [ROOT / "firmware_p4/managed_components/lvgl__lvgl", ROOT / "firmware_p4/managed_components/lvgl__lvgl/src"]
service=ROOT / "firmware_p4/components/Service/rfid"
includes.extend([service, ROOT / "tools/highboy/tests", UI, cjson,
                 service.parent / "storage_api/include", service.parent / "storage_vfs/include",
                 service.parent / "host_link", service.parent / "host_link/include",
                 service.parent / "spi_bridge/include"])
codecs=[service / name for name in ("rfid_protocol.c","rfid_modem.c","rfid_bits.c","rfid_config.c","rfid_timing.c","rfid_text.c")]
codecs+=sorted((service / "protocols").glob("*.c"))
command=[os.environ.get("CC","cc"),"-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE",*["-I"+str(path) for path in includes],str(source),str(cjson / "cJSON.c"),*map(str,codecs),str(BASE / "build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK / "test")]
subprocess.run(command,check=True,timeout=60)
started = time.monotonic()
try:
    # Each process owns its LVGL state. Snapshots include orientation and palette in the filename.
    def render_orientation(orientation):
        began = time.monotonic()
        subprocess.run([str(WORK / "test"), orientation], cwd=WORK, check=True, timeout=60)
        return f"{orientation} {time.monotonic() - began:.2f} s"

    with ThreadPoolExecutor(max_workers=2) as renderer:
        timings = list(renderer.map(render_orientation, ("portrait", "landscape")))
    print(f"RFID LVGL execution in {time.monotonic() - started:.2f} s ({', '.join(timings)})")
    print("PASS: real RFID menus, keyboard, protocols, reports, archive, library, diagnostics, "
          "cancellation, cleanup, shutdown, themes and reentry in both orientations")
finally:
    for path in WORK.glob("*.ppm"):
        path.with_suffix(".ppm.license").write_text(NOTICE)
        with Image.open(path) as render:
            render.save(path.with_suffix(".png"))
        path.with_suffix(".png.license").write_text(NOTICE)
print("Real LVGL RFID renders:",WORK)
