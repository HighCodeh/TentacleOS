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

"""Application browser releases icon widgets before registry image storage."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"apps-lifecycle"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"screens/apps/apps_ui.c").read_text()
def function(signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=source.split("#include",1)[0]+r"""
#include <assert.h>
#include <stdio.h>
#include "lvgl.h"
static lv_obj_t *s_screen,*list;
static struct {lv_obj_t *items_cont;} s_menu;
static struct {lv_image_dsc_t icon;} s_reg[4];
static int s_count;
static unsigned dropped,freed;
static void cache_drop(const void *d) {(void)d;assert(lv_obj_get_child_count(list)==0);++dropped;}
#define lv_image_cache_drop cache_drop
static void app_registry_free(void *r,int count) {(void)r;assert(lv_obj_get_child_count(list)==0);freed+=count;}
"""+function('void ui_apps_close(')+function('static void apps_deleted(')
code+=r"""
int main(void) {
 lv_init();lv_display_create(240,320);
 for(int mode=0;mode<3;++mode){
  s_screen=lv_obj_create(NULL);list=lv_obj_create(s_screen);s_menu.items_cont=list;s_count=4;
  for(int i=0;i<4;++i)lv_image_create(list);
  lv_obj_add_event_cb(s_screen,apps_deleted,LV_EVENT_DELETE,NULL);
  if(mode==0){ui_apps_close();ui_apps_close();assert(s_count==0&&!s_menu.items_cont);}
  if(mode==2){lv_obj_t *old=lv_obj_create(NULL);lv_obj_add_event_cb(old,apps_deleted,LV_EVENT_DELETE,NULL);lv_obj_delete(old);assert(s_count==4&&lv_obj_get_child_count(list)==4);}
  lv_obj_delete(s_screen);assert(!s_screen&&!s_menu.items_cont&&s_count==0);
 }
 assert(dropped==12&&freed==12);
 puts("PASS: app browser explicit close/delete, idempotent cleanup, stale delete isolation and widget-before-image release");
}
"""
(WORK/"test.c").write_text(code)
cmd=["cc","-std=gnu11","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE","-I"+str(BASE),"-I"+str(ROOT/"firmware_p4/managed_components/lvgl__lvgl"),str(WORK/"test.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(cmd,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
