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

"""Exercise shared scrollbar bounds after replacing the custom menu scrollbar."""
from pathlib import Path
import subprocess
import sys
import tempfile
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract
source = (ROOT / "firmware_p4/components/Applications/ui/components/scroll/ui_scroll.c").read_text()
production = "\n".join(extract(source, name) for name in
                       ("void ui_scroll_move(", "void ui_scroll_reveal("))
fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
typedef struct {int32_t offset, maximum; unsigned layouts, reveals;} lv_obj_t;
#define LV_ANIM_OFF 0
#define LV_ANIM_ON 1
static void lv_obj_update_layout(lv_obj_t *o) {o->layouts++;}
static int32_t lv_obj_get_scroll_top(lv_obj_t *o) {return o->offset;}
static int32_t lv_obj_get_scroll_bottom(lv_obj_t *o) {return o->maximum-o->offset;}
static int32_t lv_obj_get_scroll_y(lv_obj_t *o) {return o->offset;}
static void lv_obj_scroll_to_y(lv_obj_t *o,int32_t y,int mode) {assert(mode==LV_ANIM_OFF);o->offset=y;}
static void lv_obj_scroll_to_view(lv_obj_t *o,int mode) {assert(mode==LV_ANIM_ON);o->reveals++;}
/* PRODUCTION */
int main(void) {
 ui_scroll_move(NULL,1);ui_scroll_reveal(NULL);
 lv_obj_t list={0};
 for(int size=0;size<3;size++) {
  list.maximum=size*320;list.offset=0;
  ui_scroll_move(&list,-20);assert(list.offset==0);
  ui_scroll_move(&list,INT_MAX);assert(list.offset==list.maximum);
  ui_scroll_move(&list,INT_MAX);assert(list.offset==list.maximum);
  ui_scroll_move(&list,INT_MIN);assert(list.offset==0);
 }
 list.offset=100;list.maximum=40;ui_scroll_move(&list,10);assert(list.offset==40);
 list.maximum=-10;ui_scroll_move(&list,10);assert(list.offset==0);
 ui_scroll_reveal(&list);assert(list.reveals==1 && list.layouts==14);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-scroll-") as temporary:
 path=Path(temporary);test=path/"test.c";binary=path/"test"
 test.write_text(source.split('#include',1)[0]+fixture.replace('/* PRODUCTION */',production))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all',str(test),'-o',str(binary)],check=True)
 subprocess.run([str(binary)],check=True,timeout=10)
print('PASS: shared scroll clamps empty/shrinking/overflowing content and extreme deltas')
