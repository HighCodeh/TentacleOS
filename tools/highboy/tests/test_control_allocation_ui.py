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

"""Inject allocation failures into production shared control constructors."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "control-failures"
WORK.mkdir(parents=True, exist_ok=True)
source = (UI / "screens/audio/wav_player_ui.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK / "esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n")
(WORK / "esp_log.h").write_text(NOTICE+"#pragma once\n#define ESP_LOGE(tag, ...) ((void)(tag))\n")
(WORK / "assets_manager.h").write_text(NOTICE+'#pragma once\n#include "lvgl.h"\nstatic inline lv_image_dsc_t *assets_get(const char *p) {(void)p;return NULL;}\n')
def function(signature):
 start=source.index(signature);opening=source.index("{",start);end=opening+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
ui_theme_t current_theme;
static unsigned allocation,fail_at;
static lv_obj_t *fault_obj_create(lv_obj_t *p) {return ++allocation==fail_at?NULL:lv_obj_create(p);}
static lv_obj_t *fault_image_create(lv_obj_t *p) {return ++allocation==fail_at?NULL:lv_image_create(p);}
static lv_obj_t *fault_label_create(lv_obj_t *p) {return ++allocation==fail_at?NULL:lv_label_create(p);}
esp_err_t ui_chrome_gradient(lv_obj_t *o,lv_color_t a,lv_color_t b,int h) {(void)h;lv_obj_set_style_bg_color(o,a,0);lv_obj_set_style_bg_grad_color(o,b,0);return 0;}
#define lv_obj_create fault_obj_create
#define lv_image_create fault_image_create
#define lv_label_create fault_label_create
"""
code+='#include "'+str(UI / "components/button/control_skin_ui.c")+'"\n'
code+=r"""
#undef lv_obj_create
#undef lv_image_create
#undef lv_label_create
int main(void) {
 lv_init();lv_display_create(240,320);lv_obj_t *root=lv_obj_create(NULL);
 for(unsigned kind=0;kind<4;++kind) {
  unsigned total=0;
  for(unsigned failure=0;failure<=total;++failure) {
   fail_at=failure;allocation=0;lv_obj_t *object;
   control_skin_action_t actions[CONTROL_SKIN_FOOTER_ACTIONS];memset(actions,0xa5,sizeof(actions));
   if(kind==0) {control_skin_action_t a=control_skin_action_create(root,true);object=a.root;if(!object)assert(!a.surface&&!a.icon&&!a.label);}
   else if(kind==1) {object=control_skin_footer_create(root,actions);if(!object)for(unsigned i=0;i<CONTROL_SKIN_FOOTER_ACTIONS;++i)assert(!actions[i].root&&!actions[i].surface&&!actions[i].label&&!actions[i].icon);}
   else if(kind==3) object=control_skin_card_create(root,200,60);
   else object=control_skin_hint_create(root,"Ready UP/DOWN choose OK select BACK exit");
   if(failure==0) {assert(object);total=allocation;lv_obj_delete(object);}
   else assert(!object);
   assert(lv_obj_get_child_count(root)==0);
  }
 }
 puts("PASS: shared action/footer/hints unwind every failed object allocation and clear returned handles");
}
"""
(WORK / "test.c").write_text(NOTICE+code)
command=["cc","-std=gnu11","-g","-fsanitize=undefined,bounds","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI / "include",UI / "components/chrome/include",UI / "components/button/include",ROOT / "firmware_p4/managed_components/lvgl__lvgl"):
 command += ["-I"+str(folder)]
command += [str(WORK/"test.c"),str(UI/"components/button/control_glyphs.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
