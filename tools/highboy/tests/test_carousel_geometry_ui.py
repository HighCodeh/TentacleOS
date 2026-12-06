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

"""Shared carousel slot invariants and preserved main/compact profiles."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"carousel-geometry"
WORK.mkdir(parents=True,exist_ok=True)
notice=(UI/"include/ui_carousel.h").read_text().split("#ifndef",1)[0]
code=r"""
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "ui_carousel.h"
int main(void) {
 assert(ui_carousel_slot(0,0,0)==-1);
 assert(ui_carousel_slot(-1,0,3)==-1);
 assert(ui_carousel_slot(3,0,3)==-1);
 assert(ui_carousel_slot(0,3,3)==-1);
 for(int count=1;count<=128;++count) for(int selected=0;selected<count;++selected){
  unsigned mask=0;int visible=0;
  for(int item=0;item<count;++item){
   int slot=ui_carousel_slot(item,selected,count);
   if(item==selected)assert(slot==UI_CAROUSEL_CENTER);
   if(slot<0)continue;
   assert(slot<UI_CAROUSEL_SLOTS&&!(mask&(1u<<slot)));
   mask|=1u<<slot;visible++;
  }
  assert(visible==(count<UI_CAROUSEL_SLOTS?count:UI_CAROUSEL_SLOTS));
 }
 assert(ui_carousel_slot(0,INT_MAX-1,INT_MAX)==UI_CAROUSEL_CENTER+1);
 assert(ui_carousel_slot(INT_MAX-1,0,INT_MAX)==UI_CAROUSEL_CENTER-1);
 assert(g_ui_carousel_main[2].scale==256&&g_ui_carousel_compact[2].scale==234);
 for(int i=0;i<UI_CAROUSEL_SLOTS;++i){
  int opposite=UI_CAROUSEL_SLOTS-1-i;
  assert(g_ui_carousel_main[i].x==-g_ui_carousel_main[opposite].x);
  assert(g_ui_carousel_compact[i].x==-g_ui_carousel_compact[opposite].x);
  assert(g_ui_carousel_main[i].depth==g_ui_carousel_compact[i].depth);
 }
 puts("PASS: carousel wraparound, unique visible slots, invalid/extreme indices and shared profiles");
}
"""
(WORK/"test.c").write_text(notice+code)
command=["cc","-std=gnu11","-fsanitize=undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE","-I"+str(BASE),"-I"+str(UI/"include"),"-I"+str(ROOT/"firmware_p4/managed_components/lvgl__lvgl"),str(WORK/"test.c"),str(UI/"components/carousel/ui_carousel.c"),"-o",str(WORK/"test")]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
