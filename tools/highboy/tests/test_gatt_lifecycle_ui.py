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

"""Exercise GATT screen shutdown without a Bluetooth controller."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "gatt-lifecycle"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/bluetooth/gatt_explorer_ui.c").read_text()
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
#include "lvgl.h"
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static bool s_is_open;
static int s_lock,s_job;
static void *s_worker;
static unsigned notifications;
#define GATT_UI_JOB_NONE 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
static void xTaskNotifyGive(void *worker) {assert(worker);++notifications;}
static void tick(lv_timer_t *timer) {(void)timer;}
"""
code += function("void ui_gatt_explorer_close(") + function("static void screen_deleted(")
code += r"""
int main(void) {
 lv_init();lv_display_create(240,320);
 for(unsigned iteration=0;iteration<4;++iteration) {
  s_screen=lv_obj_create(NULL);lv_screen_load(s_screen);
  lv_obj_add_event_cb(s_screen,screen_deleted,LV_EVENT_DELETE,NULL);
  s_timer=lv_timer_create(tick,500,NULL);s_is_open=true;s_job=1;
  s_worker=iteration%2?&notifications:NULL;
  unsigned before=notifications;
  if(iteration<2) {ui_gatt_explorer_close();ui_gatt_explorer_close();assert(!s_timer&&!s_is_open&&!s_job);}
  lv_obj_t *old=s_screen,*blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(old);
  assert(!s_screen&&!s_timer&&!s_is_open&&!s_job);
  assert(notifications==before+(s_worker?(iteration<2?3:1):0));
 }
 puts("PASS: GATT navigation/deletion cancels polling and queued work, wakes worker for cleanup");
}
"""
test=WORK/"test.c"
test.write_text(source.split("#include",1)[0]+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE","-I"+str(BASE),"-I"+str(ROOT/"firmware_p4/managed_components/lvgl__lvgl"),str(test),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
