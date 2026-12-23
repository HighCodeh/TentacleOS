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

"""Exercise production theme color parsing and legacy theme transitions."""
import subprocess
import os
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[3]
ui = ROOT / "firmware_p4/components/Applications/ui"
source = (ui / "ui_theme.c").read_text()
header = (ui / "include/ui_theme.h").read_text()
colors = header[header.index("typedef struct {"):header.index("} ui_theme_t;") + len("} ui_theme_t;")]
helpers = source[source.index("static lv_color_t main_text_on_black("):
                 source.index("static void apply_black_background(")]
helpers += source[source.index("static uint32_t hex_to_int"):source.index("void ui_theme_load_settings")]
parsers = source[source.index("static void apply_conf_color"):source.index("static char *read_file_alloc")]
cjson = ROOT / "tools/dependencies/build/managed_components/espressif__cjson/cJSON"
fixture = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "cJSON.h"
typedef uint32_t lv_color_t;
#define THEME_TEXT_MIN_LUMINANCE 96
#define THEME_LEGACY_PURPLE_ACCENT 0x834EC6
#define THEME_PURPLE_SELECTED 0x00E676
#define THEME_SELECTION_MIX 96
#define THEME_COLOR_DIGITS 6
static lv_color_t lv_color_mix(lv_color_t a,lv_color_t b,uint8_t ratio) {
 uint32_t result=0;for(unsigned shift=0;shift<24;shift+=8)
  result|=(((((a>>shift)&255)*ratio+((b>>shift)&255)*(255-ratio))/255)<<shift);
 return result;
}
static bool lv_color_eq(lv_color_t a, lv_color_t b) { return a == b; }
static lv_color_t lv_color_hex(uint32_t value) { return value; }
static lv_color_t lv_color_white(void) { return 0xFFFFFF; }
// Only neutral grays here. The RFID LVGL test covers colored text with real luminance.
static uint8_t lv_color_luminance(lv_color_t value) {
 assert((value & 255) * 0x010101 == value);
 return value & 255;
}
#define CONF_KV_BUF_SIZE 64
#define CONF_SECTION_NONE 0
#define CONF_SECTION_COLORS 1
#define CONF_SECTION_PROTOCOL 2
"""
tests = r'''
int main(void) {
 parse_theme_conf("[colors]\nborder_selected=123456\nborder_accent=834EC6\ntext_main=FFFFFF\n");
 assert(current_theme.border_selected==0x123456);
 parse_theme_conf("[colors]\nborder_accent=834EC6\n");
 assert(current_theme.border_selected==THEME_PURPLE_SELECTED);
 parse_theme_json("{\"colors\":{\"border_selected\":\"0x000000\"}}");
 assert(current_theme.border_selected==0);
 parse_theme_json("{\"colors\":{\"border_accent\":\"00D9FF\",\"border_selected\":false}}");
 assert(current_theme.border_selected==lv_color_mix(0xFFFFFF,0x00D9FF,96));
 const char *invalid[]={"", "12345", "1234567", "GGGGGG", "-12345", "123456garbage"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i) {
  char conf[128];snprintf(conf,sizeof(conf),"[colors]\nborder_accent=834EC6\nborder_selected=%s\n",invalid[i]);
  parse_theme_conf(conf);assert(current_theme.border_selected==THEME_PURPLE_SELECTED);
 }
 parse_theme_conf("[colors]\nborder_selected= 0XAbCdEf \r\nborder_accent=834EC6\n");
 assert(current_theme.border_selected==0xABCDEF);
 parse_theme_conf("[colors]\nborder_selected=000000\n");assert(current_theme.border_selected==0);
 parse_theme_json("{\"colors\":{\"border_accent\":\"834EC6\"}}");
 assert(current_theme.border_selected==THEME_PURPLE_SELECTED);

 parse_theme_conf("[colors]\nicon_coverflow=original\nborder_accent=834EC6\n");
 assert(current_theme.icon_coverflow_original);
 parse_theme_json("{\"icon_coverflow\":\"original\"}");
 assert(current_theme.icon_coverflow_original);

 parse_theme_conf("[colors]\nborder_accent=00D9FF\ntext_main=FFFFFF\nicon_coverflow=123456\nicon_info=FEDCBA\n");
 assert(!current_theme.icon_coverflow_original && current_theme.icon_coverflow==0x123456 && current_theme.icon_info==0xFEDCBA);
 parse_theme_conf("[colors]\nborder_accent=834EC6\ntext_main=FFFFFF\n");
 assert(current_theme.icon_coverflow_original && current_theme.icon_coverflow==0x834EC6 && current_theme.icon_info==0xFFFFFF);
 parse_theme_json("{\"colors\":{\"border_accent\":\"00D9FF\",\"text_main\":\"FFFFFF\",\"icon_info\":\"ABCDEF\",\"icon_coverflow\":\"012345\"}}");
 assert(current_theme.icon_coverflow==0x012345 && current_theme.icon_info==0xABCDEF);
 parse_theme_json("{\"border_accent\":\"834EC6\",\"text_main\":\"FFFFFF\",\"icon_coverflow\":null,\"icon_info\":42}");
 assert(current_theme.icon_coverflow_original && current_theme.icon_coverflow==0x834EC6 && current_theme.icon_info==0xFFFFFF);
 parse_theme_conf("[colors]\nicon_coverflow=000000\nicon_info=000000\ntext_main=FFFFFF\nborder_accent=834EC6\n");
 assert(current_theme.icon_coverflow==0 && current_theme.icon_info==0);
 parse_theme_json("{\"colors\":{\"border_accent\":\"43EEBB\",\"text_main\":\"5F5F5F\"}}");
 assert(current_theme.icon_info==0xFFFFFF);
 assert(current_theme.border_selected==lv_color_mix(0xFFFFFF,0x43EEBB,96));
 parse_theme_conf("[colors]\nborder_accent=43EEBB\ntext_main=000000\n");
 assert(current_theme.icon_info==0xFFFFFF);
 assert(current_theme.border_selected==lv_color_mix(0xFFFFFF,0x43EEBB,96));
 parse_theme_conf("[colors]\nborder_accent=43EEBB\ntext_main=606060\n");
 assert(current_theme.icon_info==0x606060);
 assert(current_theme.border_selected==lv_color_mix(0x606060,0x43EEBB,96));
 parse_theme_json("{\"text_main\":\"000000\",\"border_selected\":\"000000\",\"icon_info\":\"000000\"}");
 assert(current_theme.icon_info==0 && current_theme.border_selected==0);
 parse_theme_conf("[colors]\ntext_main=010101\nicon_info=123456\nborder_selected=987654\n");
 assert(current_theme.icon_info==0x123456 && current_theme.border_selected==0x987654);
}
'''
with tempfile.TemporaryDirectory() as directory:
 path = Path(directory)
 notice = source.split("#include", 1)[0]
 (path / "test.c").write_text(notice + fixture + colors + "\nstatic ui_theme_t current_theme;\n" + helpers + parsers + tests)
 subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations", "-fsanitize=address,undefined", "-I"+str(cjson), str(path/"test.c"), str(cjson/"cJSON.c"), "-o", str(path/"test")], check=True)
 subprocess.run([str(path/"test")], check=True)
print("Independent icon/selection colors, invalid values and legacy theme transitions passed")
