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

"""Exercise responsive wave bounds and allocation cleanup with real LVGL."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "waves"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "components/waves/waves_ui.c").read_text()
NOTICE = source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE + "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n")
(WORK / "esp_log.h").write_text(NOTICE + "#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
(WORK / "assets_manager.h").write_text(NOTICE + '#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p) {(void)p;return NULL;}\n')
code=r"""
#include <assert.h>
#include <stdio.h>
#include "lvgl.h"
#include "ui_theme.h"
ui_theme_t current_theme;
static int fail_at=-1,creates;
static lv_obj_t *create_object(lv_obj_t *parent) {if(creates++==fail_at)return NULL;return lv_obj_create(parent);}
#define lv_obj_create create_object
"""
code+='#include "'+str(UI/'components/waves/waves_ui.c')+'"\n'
code+=r"""
#undef lv_obj_create
int main(void) {
 lv_init();lv_display_t *display=lv_display_create(240,320);
 lv_obj_t *screen=lv_obj_create(NULL);lv_screen_load(screen);
 for(int wide=0;wide<2;++wide) for(int light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=(ui_theme_t){.text_main=lv_color_hex(light?0:0xffffff),.border_accent=lv_color_hex(0x008888)};
  lv_obj_t *wave=waves_create(screen,LV_ALIGN_TOP_MID,0,84,LV_SYMBOL_OK,NULL);assert(wave);
  int size=wide?76:140;lv_obj_set_size(wave,size,size);lv_obj_update_layout(screen);
  for(int phase=0;phase<=255;phase+=51) {
   for(int ring=0;ring<3;++ring) waves_ring_cb(lv_obj_get_child(wave,ring),phase);
   lv_obj_update_layout(screen);lv_area_t bounds;lv_obj_get_coords(wave,&bounds);
   for(unsigned i=0;i<lv_obj_get_child_count(wave);++i) {
    lv_area_t area;lv_obj_get_coords(lv_obj_get_child(wave,i),&area);
    assert(area.x1>=bounds.x1&&area.x2<=bounds.x2&&area.y1>=bounds.y1&&area.y2<=bounds.y2);
   }
  }
  lv_obj_delete(wave);
 }
 for(fail_at=0;fail_at<5;++fail_at) {creates=0;unsigned before=lv_obj_get_child_count(screen);assert(!waves_create(screen,LV_ALIGN_CENTER,0,0,NULL,NULL));assert(lv_obj_get_child_count(screen)==before);}
 puts("PASS: responsive wave rings stay within bounds; partial allocations unwind");
}
"""
test=WORK/"test.c";test.write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/waves/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):command += ["-I"+str(folder)]
command += [str(test),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
