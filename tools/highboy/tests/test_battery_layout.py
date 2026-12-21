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
#

"""Exercise unified Power controls and layout with real LVGL and mocked battery services."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
SERVICE = ROOT / "firmware_p4/components/Service"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "power"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/connection_settings/connection_radio_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)
    return path


for name in ("st7789.h", "ui_chrome.h", "ui_metrics.h", "ui_feedback.h", "ui_manager.h",
             "ui_theme.h", "assets_manager.h", "led_control.h", "notify_ui.h"):
    write(name, "")
write("esp_err.h", """typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_FAIL -1
static const char *esp_err_to_name(int error) { (void)error; return "failure"; }
""")
write("freertos/FreeRTOS.h", """typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
""")
write("esp_log.h", "#define ESP_LOGI(tag, ...) ((void)(tag))\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
write("esp_attr.h", "#define EXT_RAM_BSS_ATTR\n")
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#define SCREEN_CONNECTION_SETTINGS 1
#define SCREEN_CONNECT_WIFI 2
#define UI_FB_NAV 1
#define NOTIFY_WARNING 1
enum { INPUT_ACTION_PRESS, INPUT_ACTION_REPEAT, INPUT_ACTION_RELEASE };
enum { INPUT_BTN_BACK, INPUT_BTN_UP, INPUT_BTN_DOWN, INPUT_BTN_LEFT, INPUT_BTN_RIGHT, INPUT_BTN_OK };
typedef struct { int action, button; } input_event_t;
static struct {
  lv_color_t screen_base, bg_primary, bg_secondary, border_selected, border_accent, border_interface;
  lv_color_t border_inactive, text_main, text_secondary, bg_item_top, bg_item_bot;
} current_theme;
static unsigned backs, notices;
static lv_image_dsc_t *assets_get(const char *path) { (void)path; return NULL; }
static int ui_screen_w(void) { return lv_display_get_horizontal_resolution(NULL); }
static int ui_screen_h(void) { return lv_display_get_vertical_resolution(NULL); }
static void ui_feedback(int event) { assert(event == UI_FB_NAV); }
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
static void ui_chrome_footer_set_text(lv_obj_t *obj, const char *text) { lv_label_set_text(lv_obj_get_child(obj, 0), text); }
static void ui_chrome_gradient(lv_obj_t *obj, lv_color_t a, lv_color_t b, int h) {
  (void)b; (void)h; lv_obj_set_style_bg_color(obj, a, 0);
}
static lv_obj_t *ui_chrome_light_title(lv_obj_t *root, const char *title) {
  lv_obj_t *label = lv_label_create(root); lv_label_set_text(label, title); return label;
}
static lv_obj_t *ui_chrome_footer(lv_obj_t *root, const char *text) {
  lv_obj_t *footer = lv_obj_create(root);
  lv_obj_set_size(footer, lv_pct(100), UI_CHROME_FOOTER_H);
  lv_obj_set_style_pad_all(footer, 0, 0); lv_obj_set_style_border_width(footer, 0, 0);
  lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_t *label = lv_label_create(footer); lv_label_set_text(label, text);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
  lv_obj_center(label); return footer;
}
static void ui_chrome_set_breadcrumb_root(const char *title) { (void)title; }
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *, void *), void *ctx) {
  assert(cb != NULL && ctx == NULL);
}
static void clear_slot(lv_event_t *event) {
  lv_obj_t **slot = lv_event_get_user_data(event);
  if (*slot == lv_event_get_target(event)) *slot = NULL;
}
static void ui_screen_load_owned(lv_obj_t **slot, lv_obj_t *root) {
  *slot = root; lv_obj_add_event_cb(root, clear_slot, LV_EVENT_DELETE, slot); lv_screen_load(root);
}
static void ui_switch_screen(int screen) { (void)screen; ++backs; }
static void led_signal_info(void) { ++notices; }
static void led_signal_error(void) { ++notices; }
static void notify(int type, const char *message) { (void)type; (void)message; ++notices; }
"""
code += r"""
#include "esp_err.h"
static lv_obj_t *ui_chrome_screen_create(void) {
  lv_obj_t *root = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(root, current_theme.screen_base, 0);
  lv_obj_set_style_pad_all(root, 0, 0); return root;
}
"""

for name in ("i2c_init.h", "bq25896.h", "battery_service.h", "msgbox_ui.h", "power_policy.h", "tos_config.h", "ui_semantic.h"):
    write(name, "")
code += r"""
#define SCREEN_SETTINGS 3
#define SCREEN_DEEP_SLEEP 4
#define UI_COL_SUCCESS 0x44cc44
#define NOTIFY_SAVED 2
#define VBUS_STATUS_USB_HOST 1
#define VBUS_STATUS_ADAPTER_PORT 2
#define VBUS_STATUS_OTG 3
#define CHARGE_STATUS_CHARGE_DONE 3
#define BATTERY_SERVICE_LIMIT_COUNT 5
#define ESP_LOGW(tag,...) ((void)(tag))
typedef int bq25896_vbus_status_t;
typedef struct {bool power_good,charging;int vbus,chg;unsigned vbus_mv,input_current_limit_ma;} bq25896_telem_t;
typedef struct {bool gauge_valid,voltage_valid,current_valid,requested;const char *status;int soc,battery_current_ma;unsigned battery_voltage_mv;bq25896_telem_t charger;} battery_charge_snapshot_t;
static struct {bool power_saving;} g_config_system;
static bool charge_valid=true;
static battery_charge_snapshot_t charge={.requested=true,.voltage_valid=true,.current_valid=true,.soc=52,.battery_current_ma=-120,.battery_voltage_mv=3800};
static unsigned limit=900;
static bool fail_save;
static int sleep_screen;
static uint16_t battery_service_charge_limit(void){return limit;}
static uint16_t battery_service_charge_limit_option(unsigned i){const unsigned values[]={300,500,600,700,900};return values[i];}
static int battery_service_set_charge_limit(unsigned value){if(fail_save)return ESP_FAIL;limit=value;return ESP_OK;}
static bool battery_service_get_charge(battery_charge_snapshot_t *out){*out=charge;return charge_valid;}
static int battery_service_request_charge(bool on){charge.requested=on;return ESP_OK;}
static int tos_config_set_power_saving(bool on){g_config_system.power_saving=on;return ESP_OK;}
static void power_policy_show_shutdown_dialog(void){}
static void msgbox_open(const char*a,const char*b,void*c,void*d,void*e){(void)a;(void)b;(void)c;(void)d;(void)e;}
static int i2c_get_bus(void){return 0;}
static int i2c_master_probe(int b,int a,int ms){(void)b;(void)a;(void)ms;return ESP_FAIL;}
static unsigned bq25896_reg_raw(unsigned r){(void)r;return 0;}
static lv_obj_t *ui_chrome_header(lv_obj_t *p,const char*t,const char*i){(void)i;return ui_chrome_light_title(p,t);}
"""
for path in (UI / "components/button/control_glyphs.c",
             UI / "components/button/control_skin_ui.c",
             UI / "components/scroll/ui_scroll.c",
             UI / "components/file_icon/file_icon_ui.c",
             UI / "components/list/ui_list.c",
             UI / "components/toggle/toggle_ui.c",
             UI / "components/intensity_bar/intensity_bar_ui.c",
             UI / "components/menu_component/menu_component_ui.c",
             UI / "screens/power/power_ui.c"):
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code += r"""
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*b){(void)a;(void)b;lv_display_flush_ready(d);}
static void check_bounds(void){
 lv_obj_update_layout(s_screen);
 lv_obj_t *labels[]={s_pct,s_volt,s_state,s_src};
 for(unsigned i=0;i<4;i++){
  lv_area_t a;lv_obj_get_coords(labels[i],&a);
  assert(a.x1>=0 && a.x2<ui_screen_w() && a.y1>=UI_CHROME_HEADER_H && a.y2<LIST_Y);
 }
 for(int i=0;i<ACT_COUNT;i++){
  s_sel=i;refresh_selection();lv_obj_update_layout(s_screen);
  lv_area_t a;lv_obj_get_coords(s_row[i],&a);
  assert(a.x1>=0 && a.x2<ui_screen_w());
 }
}
int main(void){
 lv_init();lv_display_t*d=lv_display_create(240,320);
 static uint8_t buffer[320*20*2];lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 lv_obj_t *blank=lv_screen_active();
 for(unsigned wide=0;wide<2;wide++)for(unsigned theme=0;theme<2;theme++){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(theme?0xffffff:0x101010);current_theme.bg_secondary=current_theme.screen_base;
  current_theme.text_main=lv_color_hex(theme?0:0xffffff);current_theme.text_secondary=current_theme.text_main;current_theme.border_accent=current_theme.text_main;
  ui_power_open();assert(s_screen && s_timer);check_bounds();
  assert(!strcmp(lv_label_get_text(s_row_val[ACT_CURRENT]),"-120 mA"));
  limit=900;change_limit(true);assert(limit==300);change_limit(false);assert(limit==900);
  fail_save=true;change_limit(true);assert(limit==900);fail_save=false;
  charge_valid=false;refresh_telem();assert(!strcmp(lv_label_get_text(s_pct),"--%"));charge_valid=true;
  bool requested=charge.requested;do_action(ACT_CHARGE);assert(charge.requested!=requested);
  do_action(ACT_SAVER);assert(g_config_system.power_saving);do_action(ACT_SAVER);assert(!g_config_system.power_saving);
  do_action(ACT_SLEEP);assert(backs>0);
  ui_power_close();ui_power_close();assert(!s_timer);
  lv_screen_load(blank);lv_obj_delete(s_screen);assert(!s_screen);
 }
 puts("PASS unified Power: both layouts/themes, limits and failed saves, charging, saver, sleep and close/delete");
}
"""
test = WORK / "test.c"
test.write_text(NOTICE + code)
command = [os.environ.get("CC", "cc"), "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
           "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I" + str(WORK), "-I" + str(BASE)]
for folder in ("screens/power", "screens/connection_settings", "components/keyboard", "components/menu_component", "components/toggle", "components/intensity_bar", "components/button", "components/file_icon"):
    command += ["-I" + str(UI / folder / "include")]
command += ["-I" + str(UI / "include"), "-I" + str(ROOT / "common/metadata"), "-I" + str(SERVICE / "connection_settings/include"),
            "-I" + str(SERVICE / "storage_api/include"),
            "-I" + str(ROOT / "firmware_p4/managed_components/lvgl__lvgl"), str(test),
            str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], check=True, timeout=30)
