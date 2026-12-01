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

import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]

def function(source, signature):
    start = source.index(signature)
    body = source.index("{", start)
    depth = 1
    end = body + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"

driver = (ROOT / "firmware_p4/components/Drivers/st7789/st7789.c").read_text()
assert "lcd_set_rotation(" not in function(driver, "esp_err_t st7789_init(")
monitor = (ROOT / "firmware_p4/components/Core/sys_monitor.c").read_text()
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define MAX_BRIGHTNESS 100
#define TOS_PATH_CONFIG_SCREEN "/sdcard/config/screen.conf"
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
typedef struct {uint8_t brightness, rotation;} display_config_t;
static struct {int brightness, rotation, auto_lock_seconds; bool auto_dim; char theme[16];} g_config_screen;
static int saves, errors, applied, saved_brightness, save_result, health_result, probes;
static bool mounted=true;
static bool s_is_ui_expected=true;
#define atomic_load(p) (*(p))
static int alerts;
static void led_signal_warning(void) {}
static void safeguard_alert(const char *title,const char *message) {(void)title;(void)message;++alerts;}
static int tos_config_save(const char *path,const char *module) {
 assert(!strcmp(path,TOS_PATH_CONFIG_SCREEN) && !strcmp(module,"screen"));
 ++saves;saved_brightness=g_config_screen.brightness;return save_result;
}
static void led_signal_error(void) {++errors;}
static void lcd_apply_brightness(uint8_t level) {applied=level;}
static bool asleep;
static bool power_sleep_defer_storage_health(void) {return asleep;}
static bool storage_is_mounted(void) {return mounted;}
static int storage_check_health(void) {++probes;return health_result;}
'''
for signature in ["static display_config_t load_display_config(", "static void save_display_config(",
                  "void lcd_set_brightness(", "uint8_t lcd_get_brightness("]:
    code += function(driver, signature)
settings = (ROOT / "firmware_p4/components/Applications/ui/screens/settings/display_settings_ui.c").read_text()
code += "#define ROW_BRIGHTNESS 0\n#define BRIGHTNESS_STEP_PCT 20\nstatic int s_menu;\nstatic int menu_component_get_intensity(void *menu, int row) {(void)menu;(void)row;return 2;}\n"
code += function(settings, "static void preview_brightness(")
code += function(monitor, "static void check_storage_health(")
panel = (ROOT / "firmware_p4/components/Applications/ui/components/dropdown/dropdown_ui.c").read_text()
create = function(panel, "void dropdown_ui_create(")
# Exercise the actual creation sequence with widget construction reduced to its setter.
start = create.index("  sl_value[")
end = create.index("  lv_obj_t *mini", start)
code += r'''
#define SLIDER_COUNT 2
#define SLIDER_BRIGHT 0
#define SLIDER_SOUND 1
#define BRIGHTNESS_MIN_PCT 20
#define SLIDER_MIN_FILL_PCT 1
static int sl_value[SLIDER_COUNT];
static void *sl_fill[SLIDER_COUNT], *sl_val[SLIDER_COUNT];
static struct {int volume;} g_config_system;
#define lv_pct(v) (v)
static void lv_obj_set_width(void *obj,int width) {(void)obj;(void)width;}
static void lv_label_set_text_fmt(void *obj,const char *fmt,int value) {(void)obj;(void)fmt;(void)value;}
static void audio_i2s_set_volume(uint8_t value) {(void)value;}
'''
code += function(panel, "static void set_slider(")
code += r'''
static void make_slider(void *parent,int idx,const char *icon) {
 (void)parent;(void)icon;sl_fill[idx]=&sl_value[idx];set_slider(idx,sl_value[idx]);
}
static void create_panel_sliders(void) {
 void *slide_panel=NULL;
''' + create[start:end] + "}\n"

code += r'''
int main(void) {
 g_config_screen.brightness=100;g_config_system.volume=45;
 sl_value[SLIDER_BRIGHT]=80;create_panel_sliders();
 assert(applied==100 && g_config_screen.brightness==100 && saves==0);
 g_config_screen.brightness=60;create_panel_sliders();
 assert(applied==60 && sl_value[SLIDER_BRIGHT]==60 && saves==0);
 g_config_screen.brightness=80;g_config_screen.rotation=2;
 g_config_screen.auto_lock_seconds=60;g_config_screen.auto_dim=true;
 strcpy(g_config_screen.theme,"custom");
 lcd_set_brightness(40);
 assert(saves==1 && saved_brightness==40 && applied==40);
 assert(lcd_get_brightness()==40 && g_config_screen.brightness==40);
 lcd_apply_brightness(8);lcd_apply_brightness(0);
 assert(lcd_get_brightness()==40 && saves==1);
 lcd_apply_brightness(g_config_screen.brightness);assert(applied==40);
 assert(g_config_screen.rotation==2 && g_config_screen.auto_dim);
 assert(g_config_screen.auto_lock_seconds==60 && !strcmp(g_config_screen.theme,"custom"));
 preview_brightness();assert(g_config_screen.brightness==40 && applied==40 && saves==1);
 save_result=ESP_FAIL;lcd_set_brightness(60);
 assert(errors==1 && lcd_get_brightness()==60 && applied==60);
 asleep=true;check_storage_health();assert(probes==0);asleep=false;
 health_result=ESP_FAIL;check_storage_health();assert(probes==1 && mounted && alerts==1);
 check_storage_health();assert(alerts==1);
 health_result=ESP_ERR_INVALID_STATE;check_storage_health();assert(probes==3 && mounted && alerts==1);
 health_result=ESP_OK;check_storage_health();
 health_result=ESP_FAIL;check_storage_health();assert(alerts==2);
 mounted=false;check_storage_health();assert(probes==5);
}
'''
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory)
    (work/"test.c").write_text(driver.split("#include", 1)[0] + code)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined",
                    str(work/"test.c"), "-o", str(work/"test")], check=True)
    subprocess.run([str(work/"test")], check=True)
print("PASS: brightness shared state, transient dim/wake, preserved settings, save failure and nondestructive health failure")
