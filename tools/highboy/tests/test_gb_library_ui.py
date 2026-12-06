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

"""Exercise the ROM picker with real LVGL and mocked storage/emulator boundaries."""
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "gb-library"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "include/ui_list.h").read_text().split("#ifndef", 1)[0]
headers = {
    "esp_err.h": "typedef int esp_err_t;",
    "esp_attr.h": "#define EXT_RAM_BSS_ATTR",
    "esp_log.h": "#define ESP_LOGE(tag, ...) ((void)(tag))",
    "input_manager.h": """
typedef enum { INPUT_BTN_UP, INPUT_BTN_DOWN, INPUT_BTN_LEFT, INPUT_BTN_RIGHT,
 INPUT_BTN_OK, INPUT_BTN_BACK } input_button_t;
typedef enum { INPUT_ACTION_PRESS, INPUT_ACTION_RELEASE, INPUT_ACTION_REPEAT } input_action_t;
typedef struct { input_button_t button; input_action_t action; } input_event_t;
static bool input_is_down(input_button_t button) { (void)button; return false; }
""",
    "ui_manager.h": """
#define SCREEN_GAMES_MENU 1
static int switched_screen;
static void ui_switch_screen(int id) { switched_screen=id; }
static void ui_input_lock(int ms) { (void)ms; }
static void ui_input_set_screen_handler(void (*fn)(const input_event_t*,void*), void *ctx) { (void)fn; (void)ctx; }
static void ui_screen_load_owned(lv_obj_t **owner, lv_obj_t *screen) { *owner=screen; lv_screen_load(screen); }
""",
    "msgbox_ui.h": "static void msgbox_open_info(void *a,const char *b,const char *c,lv_color_t d) { (void)a;(void)b;(void)c;(void)d; }",
    "st7789.h": "static int lcd_get_rotation(void) { return 0; } static void lcd_set_rotation(int r) { (void)r; }",
    "storage_init.h": "static bool storage_is_mounted(void) { return true; } static void storage_init(void) {}",
    "ui_feedback.h": "#define UI_FB_NAV 1\nstatic void ui_feedback(int v) { (void)v; }",
}
for name, body in headers.items():
    (WORK / name).write_text(NOTICE + "#pragma once\n" + body + "\n")
code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "game_cover.h"
#include "gb_highboy.h"
ui_theme_t current_theme;
static int launched, released, rom_count=12, next_entry;
static bool finished;
lv_color_t ui_theme_get_accent(void) { return current_theme.border_accent; }
esp_err_t ui_chrome_gradient(lv_obj_t *obj,lv_color_t a,lv_color_t b,int h) {
 (void)h;lv_obj_set_style_bg_color(obj,a,0);lv_obj_set_style_bg_grad_color(obj,b,0);return 0;
}
lv_obj_t *ui_chrome_header(lv_obj_t *p,const char *t,const char *i) { (void)t;(void)i;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_HEADER_H);return o; }
lv_obj_t *ui_chrome_footer(lv_obj_t *p,const char *t) { (void)t;lv_obj_t *o=lv_obj_create(p);lv_obj_set_size(o,LV_PCT(100),UI_CHROME_FOOTER_H);lv_obj_align(o,LV_ALIGN_BOTTOM_MID,0,0);return o; }
lv_obj_t *game_cover_create(lv_obj_t *p) { return lv_image_create(p); }
bool game_cover_show_rom(lv_obj_t *o,const char *p,int w,int h) { (void)o;(void)p;(void)w;(void)h;return false; }
void game_cover_release(void) { ++released; }
void highboy_gb_start(const char *p) { assert(strstr(p,".gb"));++launched;finished=false; }
bool highboy_gb_finished(void) { return finished; }
const char *highboy_gb_last_error(void) { return ""; }
bool highboy_gb_validate_rom(const char *p,char *r,size_t n) { (void)p;(void)n;r[0]=0;return true; }
static DIR *fixture_opendir(const char *path) {
 if (strcmp(path,"/sdcard/games/gameboy")) return NULL;
 next_entry=0;return (DIR *)&next_entry;
}
static struct dirent *fixture_readdir(DIR *dir) {
 (void)dir;static struct dirent entry;
 if (next_entry >= rom_count) return NULL;
 snprintf(entry.d_name,sizeof(entry.d_name),"Game_%02d_with_a_long_filename.gb",next_entry++);
 return &entry;
}
static int fixture_closedir(DIR *dir) { (void)dir;return 0; }
static int fixture_stat(const char *path,struct stat *st) { (void)path;memset(st,0,sizeof(*st));st->st_mode=S_IFREG;st->st_size=32768;return 0; }
#define opendir fixture_opendir
#define readdir fixture_readdir
#define closedir fixture_closedir
#define stat(...) fixture_stat(__VA_ARGS__)
#include "GB_SOURCE"
#undef opendir
#undef readdir
#undef closedir
#undef stat
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p) { (void)a;(void)p;lv_display_flush_ready(d); }
static void press(input_button_t button) { input_event_t e={.button=button,.action=INPUT_ACTION_PRESS};gb_input(&e,NULL);lv_obj_update_layout(s_scr); }
static void check_list(void) {
 lv_obj_update_layout(s_scr);
 lv_area_t list;lv_obj_get_coords(s_list,&list);
 assert(list.y1 >= UI_CHROME_HEADER_H);
 assert(list.y2 < ui_screen_h()-UI_CHROME_FOOTER_H);
 lv_area_t counter;lv_obj_get_coords(s_counter,&counter);
 assert(counter.y2 < ui_screen_h()-UI_CHROME_FOOTER_H);
 lv_area_t title,meta;lv_obj_get_coords(s_title,&title);lv_obj_get_coords(s_meta,&meta);
 assert(title.y2 < meta.y1 && meta.y2 < counter.y1);
 for(int i=0;i<ROM_VISIBLE_ROWS;++i) {
   lv_area_t row,title,detail;lv_obj_get_coords(s_rows[i].root,&row);
   lv_obj_get_coords(s_rows[i].title,&title);lv_obj_get_coords(s_rows[i].detail,&detail);
   assert(title.x1>=row.x1 && title.x2<=row.x2);
   assert(title.y2<detail.y1 && detail.y2<=row.y2);
 }
}
int main(void) {
 lv_init();lv_display_t *d=lv_display_create(240,320);
 static uint8_t pixels[320*40*4];lv_display_set_buffers(d,pixels,NULL,sizeof(pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
   lv_display_set_resolution(d,wide?320:240,wide?240:320);
   current_theme=(ui_theme_t){.bg_primary=lv_color_hex(light?0xeeeeee:0x111111),.text_main=lv_color_hex(light?0x111111:0xffffff),.text_secondary=lv_color_hex(light?0x333333:0xcccccc),.border_accent=lv_color_hex(0x008888)};
   s_sel=0;rom_count=12;ui_gb_open();assert(s_count==12);check_list();
   for(int i=0;i<11;++i) {press(INPUT_BTN_DOWN);assert(s_sel==i+1);check_list();}
   press(INPUT_BTN_DOWN);assert(s_sel==0);press(INPUT_BTN_UP);assert(s_sel==11);
   press(INPUT_BTN_OK);assert(s_controls_panel);press(INPUT_BTN_BACK);assert(!s_controls_panel && !s_launched);
   press(INPUT_BTN_OK);press(INPUT_BTN_OK);assert(s_launched);finished=true;finish_tick(NULL);assert(!s_launched);finish_tick(NULL);
   press(INPUT_BTN_BACK);assert(switched_screen==SCREEN_GAMES_MENU);
   ui_gb_close();assert(!s_poll);ui_gb_close();
   rom_count=0;ui_gb_open();assert(s_count==0);press(INPUT_BTN_BACK);ui_gb_close();
 }
 assert(launched==4 && released>=4);
 puts("PASS: ROM library navigation, shared row bounds, themes/orientations, control cancellation, emulator return, empty library and timer cleanup");
}
"""
code = code.replace("GB_SOURCE", str(UI / "screens/games/gb_ui.c"))
source = WORK / "test.c"
source.write_text(NOTICE + code)
command = [os.environ.get("CC", "cc"), "-std=gnu11", "-g", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE"]
for folder in (WORK, BASE, UI / "include", UI / "components/chrome/include", UI / "components/button/include", UI / "components/file_icon/include", UI / "screens/games/include", ROOT / "firmware_p4/components/Applications/gameboy/include", ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
    command += ["-I" + str(folder)]
command += [str(source)]
for filename in ("scroll/ui_scroll.c", "list/ui_list.c", "button/control_skin_ui.c", "button/control_glyphs.c", "file_icon/file_icon_ui.c"):
    command += [str(UI / "components" / filename)]
command += [str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], cwd=WORK, check=True, timeout=30)
