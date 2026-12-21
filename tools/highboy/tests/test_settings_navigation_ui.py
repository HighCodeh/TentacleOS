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

"""Exercise connection settings drafts, automatic save results and lifecycle with real LVGL."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
SERVICE = ROOT / "firmware_p4/components/Service"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "menu-navigation"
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
static int last_screen, from_screen;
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
static void ui_switch_screen(int screen) { last_screen = screen; ++backs; }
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

write("app_registry.h", "")
manager=(UI/"include/ui_manager.h").read_text()
a=manager.index("typedef enum {");b=manager.index("} screen_id_t;",a)+len("} screen_id_t;")
code=code.replace("static unsigned backs, notices;",manager[a:b]+"\nstatic unsigned backs, notices;")
code += r"""
static screen_id_t ui_current_screen(void){return (screen_id_t)from_screen;}
static void app_registry_launch(const char *name){assert(!strcmp(name,"Wardrive"));}
"""
for path in (UI / "components/button/control_glyphs.c",
             UI / "components/button/control_skin_ui.c",
             UI / "components/scroll/ui_scroll.c",
             UI / "components/file_icon/file_icon_ui.c",
             UI / "components/list/ui_list.c",
             UI / "components/toggle/toggle_ui.c",
             UI / "components/intensity_bar/intensity_bar_ui.c",
             UI / "components/menu_component/menu_component_ui.c",
             UI / "screens/wifi/wifi_ui.c"):
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
packets=(UI/"screens/wifi/wifi_packets_ui.c").read_text()
def packet_function(signature):
    start=packets.index(signature);end=packets.index("{",start)+1;depth=1
    while depth:
        depth+=(packets[end]=="{")-(packets[end]=="}");end+=1
    return packets[start:end].replace("s_view", "packet_view").replace("build_list_view", "packet_build_list_view")+"\n"
code += r"""
typedef enum {WIFI_SNIFFER_TYPE_RAW,WIFI_SNIFFER_TYPE_BEACON,WIFI_SNIFFER_TYPE_EAPOL} wifi_sniffer_type_t;
typedef enum {WIFI_ANALYSIS_BAND_DUAL,WIFI_ANALYSIS_BAND_2G,WIFI_ANALYSIS_BAND_5G} wifi_analysis_band_t;
"""
start=packets.index("typedef struct {\n  const char *name;")
end=packets.index("static lv_obj_t *s_screen;",start)
code += packets[start:end]
code += r"""
static view_t packet_view;
static bool s_worker_busy,s_poll_run;
static int captures;
static void clear_live_refs(void){}
static bool build_live_view(int selected){assert(selected>=0 && selected<(int)MODES_COUNT);return true;}
static void start_capture(void){captures++;}
"""
code += packet_function("static void build_list_view(void) {")
code += packet_function("static void wifi_packets_input(")
code += r"""
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*b){(void)a;(void)b;lv_display_flush_ready(d);}
static void key(int button){input_event_t e={.action=INPUT_ACTION_PRESS,.button=button};wifi_menu_input(&e,NULL);}
int main(void){
 lv_init();lv_display_t*d=lv_display_create(240,320);static uint8_t buffer[320*20*2];
 lv_display_set_buffers(d,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(unsigned wide=0;wide<2;wide++)for(unsigned theme=0;theme<2;theme++){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(theme?0xffffff:0x101010);current_theme.bg_secondary=current_theme.screen_base;
  current_theme.text_main=lv_color_hex(theme?0:0xffffff);current_theme.border_accent=current_theme.text_main;
  from_screen=SCREEN_MENU;ui_wifi_menu_open();assert(s_view==WIFI_VIEW_MAIN && s_menu.item_count==5);
  assert(MAIN_ITEMS[0].target==SCREEN_CONNECT_WIFI);
  menu_component_select(&s_menu,2);key(INPUT_BTN_OK);assert(s_view==WIFI_VIEW_RECON);
  for(unsigned i=0;i<GROUPS[WIFI_VIEW_RECON].count;i++){
   menu_component_select(&s_menu,i);lv_obj_update_layout(s_screen);
   lv_area_t a;lv_obj_get_coords(s_menu.items[i],&a);assert(a.x1>=0 && a.x2<ui_screen_w());
   int target=GROUPS[WIFI_VIEW_RECON].items[i].target;
   if(target==SCREEN_WARDRIVE)continue;
   key(INPUT_BTN_OK);assert(last_screen==target);
   from_screen=target;ui_wifi_menu_open();assert(s_view==WIFI_VIEW_RECON && menu_component_get_selected(&s_menu)==(int)i);
  }
  key(INPUT_BTN_BACK);assert(s_view==WIFI_VIEW_MAIN);
  menu_component_select(&s_menu,4);key(INPUT_BTN_OK);assert(s_view==WIFI_VIEW_TESTS);
  menu_component_select(&s_menu,0);key(INPUT_BTN_OK);
  assert(s_view==WIFI_VIEW_CAPTIVE_PORTAL);
  assert(GROUPS[WIFI_VIEW_CAPTIVE_PORTAL].count==2);
  menu_component_select(&s_menu,0);key(INPUT_BTN_OK);
  assert(last_screen==SCREEN_WIFI_EVIL_TWIN);
  from_screen=last_screen;ui_wifi_menu_open();assert(s_view==WIFI_VIEW_CAPTIVE_PORTAL);
  key(INPUT_BTN_BACK);assert(s_view==WIFI_VIEW_TESTS);
  menu_component_select(&s_menu,0);key(INPUT_BTN_OK);
  assert(s_view==WIFI_VIEW_CAPTIVE_PORTAL);
  menu_component_select(&s_menu,1);key(INPUT_BTN_OK);
  assert(last_screen==SCREEN_WIFI_COMMON_PORTAL);
  from_screen=last_screen;ui_wifi_menu_open();assert(s_view==WIFI_VIEW_CAPTIVE_PORTAL);
  key(INPUT_BTN_BACK);assert(s_view==WIFI_VIEW_TESTS);
  menu_component_select(&s_menu,1);key(INPUT_BTN_OK);
  assert(last_screen==SCREEN_WIFI_ATTACK_MENU);
  from_screen=last_screen;ui_wifi_menu_open();assert(s_view==WIFI_VIEW_TESTS);
  key(INPUT_BTN_BACK);key(INPUT_BTN_BACK);assert(last_screen==SCREEN_MENU);
 }
 from_screen=SCREEN_WIFI_HANDSHAKE;packet_build_list_view();
 assert(s_menu.item_count==(int)MODES_COUNT+1 && menu_component_get_selected(&s_menu)==HANDSHAKE_ROW);
 input_event_t event={.action=INPUT_ACTION_PRESS,.button=INPUT_BTN_OK};
 wifi_packets_input(&event,NULL);assert(last_screen==SCREEN_WIFI_HANDSHAKE && captures==0);
 menu_component_select(&s_menu,0);wifi_packets_input(&event,NULL);assert(captures==1);
 event.button=INPUT_BTN_BACK;wifi_packets_input(&event,NULL);assert(last_screen==SCREEN_WIFI_MENU);
 puts("PASS Wi-Fi groups: reachability, BACK restoration, retained selection, both orientations/themes");
}
"""
test = WORK / "test.c"
test.write_text(NOTICE + code)
command = [os.environ.get("CC", "cc"), "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
           "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I" + str(WORK), "-I" + str(BASE)]
for folder in ("screens/wifi", "screens/connection_settings", "components/keyboard", "components/menu_component", "components/toggle", "components/intensity_bar", "components/button", "components/file_icon"):
    command += ["-I" + str(UI / folder / "include")]
command += ["-I" + str(UI / "include"), "-I" + str(ROOT / "common/metadata"), "-I" + str(SERVICE / "connection_settings/include"),
            "-I" + str(SERVICE / "storage_api/include"),
            "-I" + str(ROOT / "firmware_p4/managed_components/lvgl__lvgl"), str(test),
            str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], check=True, timeout=30)
