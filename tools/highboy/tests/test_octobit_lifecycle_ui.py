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

"""Verify Octobit refresh ownership on navigation and object deletion."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "octobit-lifecycle"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/octobit/octobit_status_ui.c").read_text()
def function(signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"
code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
static lv_obj_t *s_screen,*s_sellist,*s_counter,*s_row[8],*s_val_lbl[8];
static lv_timer_t *s_timer;
static int refreshes;
static void refresh_values(void) {refreshes++;}
"""
code += function("static void refresh_cb(") + function("void ui_octobit_status_close(") + function("static void screen_deleted(")
code += r"""
int main(void) {
 lv_init();lv_display_create(240,320);
 for(int iteration=0;iteration<4;++iteration) {
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);
  lv_obj_add_event_cb(s_screen,screen_deleted,LV_EVENT_DELETE,NULL);
  s_sellist=lv_obj_create(s_screen);s_counter=lv_label_create(s_screen);
  s_row[0]=lv_obj_create(s_sellist);s_val_lbl[0]=lv_label_create(s_row[0]);
  s_timer=lv_timer_create(refresh_cb,1000,NULL);
  int before=refreshes;refresh_cb(s_timer);assert(refreshes==before+1);
  lv_obj_t *old=s_screen;
  if(iteration%2==0) {ui_octobit_status_close();ui_octobit_status_close();assert(s_timer==NULL);}
  lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);
  assert(s_timer==NULL && s_screen==NULL && s_sellist==NULL && s_counter==NULL);
  for(int i=0;i<8;++i) assert(s_row[i]==NULL && s_val_lbl[i]==NULL);
  ui_octobit_status_close();
 }
 puts("PASS: Octobit repeated close, deletion fallback and refresh ownership");
}
"""
test = WORK / "test.c"
test.write_text(source.split("#include",1)[0] + code)
command = ["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I"+str(BASE), "-I"+str(ROOT / "firmware_p4/managed_components/lvgl__lvgl"), str(test), str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(command, check=True, timeout=60)
subprocess.run([str(WORK / "test")], check=True, timeout=30)
