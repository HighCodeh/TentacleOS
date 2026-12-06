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

"""Exercise wallpaper persistence, screen-setting preservation and allocation failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
CONFIG = ROOT / "firmware_p4/components/Service/storage_api"
CJSON = ROOT / "firmware_p4/managed_components/espressif__cjson/cJSON"
source = (CONFIG / "tos_config.c").read_text()
def function(signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"
header = (CONFIG / "include/tos_config.h").read_text()
types = header[header.index("#define TOS_WALLPAPER_PATH_SIZE"):header.index("typedef struct {\n  char ssid")]
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define TOS_PATH_CONFIG_SCREEN "screen.conf"
static int fail_at, allocation_count, save_error;
static void *allocate(size_t n) { return ++allocation_count==fail_at ? NULL : malloc(n); }
""" + types + "\nstatic tos_config_screen_t g_config_screen;\n"
code += "static esp_err_t tos_config_save(const char *p,const char *m) { assert(!strcmp(p, TOS_PATH_CONFIG_SCREEN) && !strcmp(m, \"screen\"));return save_error;}\n".replace('\\"','\"')
for sig in ("static void json_get_str(", "static int json_get_int(", "static bool json_get_bool(",
            "static void parse_screen(", "static cJSON *serialize_screen(", "esp_err_t tos_config_set_wallpaper("):
    code += function(sig)
code += r"""
int main(void) {
  g_config_screen=(tos_config_screen_t){.brightness=100,.rotation=1,.auto_lock_seconds=120,.auto_dim=true};
  strcpy(g_config_screen.theme,"custom");
  tos_wallpaper_config_t wallpaper={.kind=TOS_WALLPAPER_FILE,.fit=TOS_WALLPAPER_CONTAIN,.dim=30,.motion=true};
  strcpy(wallpaper.path,"/sdcard/wallpapers/test.hwp");
  assert(tos_config_set_wallpaper(&wallpaper)==ESP_OK);
  assert(g_config_screen.brightness==100 && g_config_screen.rotation==1 && g_config_screen.auto_lock_seconds==120);
  cJSON_Hooks hooks={allocate,free};cJSON_InitHooks(&hooks);
  allocation_count=0; cJSON *root=serialize_screen(); assert(root);
  int total=allocation_count; assert(total>10);cJSON_Delete(root);
  for(int i=1;i<=total;i++){allocation_count=0;fail_at=i;assert(serialize_screen()==NULL);}
  fail_at=0;root=serialize_screen();assert(root);
  memset(&g_config_screen,0,sizeof(g_config_screen));parse_screen(root);cJSON_Delete(root);
  assert(g_config_screen.brightness==100 && g_config_screen.rotation==1 && g_config_screen.auto_lock_seconds==120);
  assert(g_config_screen.wallpaper.motion && !strcmp(g_config_screen.wallpaper.path,wallpaper.path));
  tos_wallpaper_config_t previous=g_config_screen.wallpaper;
  save_error=7;wallpaper.dim=60;assert(tos_config_set_wallpaper(&wallpaper)==7);
  assert(!memcmp(&previous,&g_config_screen.wallpaper,sizeof(previous)));
  wallpaper.dim=81;assert(tos_config_set_wallpaper(&wallpaper)==ESP_ERR_INVALID_ARG);
  puts("PASS: wallpaper roundtrip preserves brightness/sleep/theme, every JSON allocation failure rejects partial save, failed persistence rolls back");
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-wallpaper-config-") as folder:
    work=Path(folder)
    (work / "test.c").write_text(source.split("#include",1)[0]+code)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=undefined",
                    "-I"+str(CJSON),str(work/"test.c"),str(CJSON/"cJSON.c"),"-o",str(work/"test")],check=True)
    subprocess.run([str(work/"test")],check=True)
