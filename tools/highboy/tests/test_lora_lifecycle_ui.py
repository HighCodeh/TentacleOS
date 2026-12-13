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

"""Check LoRa screen timer cleanup independently of radio hardware."""
from pathlib import Path
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "lora-lifecycle"
WORK.mkdir(parents=True, exist_ok=True)
for name,timer in (("mqtt","s_refresh"),("rnode","s_refresh_timer"),("telemetry","s_spark_timer"),("traceroute","s_poll_timer"),("securedm","s_poll")):
 source=(UI/f"screens/lora/lora_{name}_ui.c").read_text()
 def function(signature):
  start=source.index(signature);end=source.index("{",start)+1;depth=1
  while depth:
   depth+=(source[end]=="{")-(source[end]=="}");end+=1
  return source[start:end]+"\n"
 code=source.split("#include",1)[0]+"""
#include <assert.h>
#include <stdio.h>
#include "lvgl.h"
static lv_obj_t *s_screen;
static unsigned stops;
static void lora_lab_stop(void) {++stops;}
static void mt_mod_traceroute_cancel(void) {++stops;}
static void tick(lv_timer_t *t) {(void)t;}
"""+f"static lv_timer_t *{timer};\n"
 code+=function(f"void ui_lora_{name}_close(")+function("static void screen_deleted(")
 if name=="mqtt":
  code+='static unsigned refreshes;\nstatic void refresh_status(void) {++refreshes;}\n'+function('static void refresh_timer(')
 code+=f"""
int main(void) {{
 lv_init();lv_display_create(240,320);
 for(int i=0;i<4;++i) {{
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);
  lv_obj_add_event_cb(s_screen,screen_deleted,LV_EVENT_DELETE,NULL);
  {timer}=lv_timer_create(tick,250,NULL);assert({timer});
  {"lv_obj_t *modal=lv_obj_create(NULL);lv_screen_load(modal);refresh_timer(s_refresh);assert(s_refresh);unsigned prior=refreshes;lv_screen_load(s_screen);refresh_timer(s_refresh);assert(refreshes==prior+1);lv_obj_delete(modal);" if name=="mqtt" else ""}
  if(i%2) {{ui_lora_{name}_close();ui_lora_{name}_close();assert(!{timer});}}
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);
  assert(!s_screen&&!{timer});
 }}
 assert(stops=={8 if name in ('rnode','traceroute') else 0});
 puts("PASS: {name} explicit close and delete fallback");
}}
"""
 test=WORK/f"{name}.c";test.write_text(code)
 command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE","-I"+str(BASE),"-I"+str(ROOT/"firmware_p4/managed_components/lvgl__lvgl"),str(test),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/name)]
 subprocess.run(command,check=True,timeout=60)
 subprocess.run([str(WORK/name)],check=True,timeout=30)
