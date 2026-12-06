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

"""Shared chrome allocation failure and transactional footer replacement."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/"firmware_p4/components/Applications/ui"
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/"chrome-failures"
WORK.mkdir(parents=True,exist_ok=True)
source=(UI/"components/chrome/ui_chrome.c").read_text()
NOTICE=source.split("#include",1)[0]
(WORK/"esp_err.h").write_text(NOTICE+"#pragma once\ntypedef int esp_err_t;\n")
def function(signature):
 start=source.index(signature);end=source.index("{",start)+1;depth=1
 while depth:
  depth+=(source[end]=="{")-(source[end]=="}");end+=1
 return source[start:end]+"\n"
code=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#define ESP_LOGE(tag,...) ((void)(tag))
static const char *TAG="TEST";
ui_theme_t current_theme;
static unsigned allocation,fail_at,headers;
static bool s_status_enabled=true,fail_hint;
static lv_obj_t *fault_obj_create(lv_obj_t *p) {return ++allocation==fail_at?NULL:lv_obj_create(p);}
static lv_obj_t *fault_label_create(lv_obj_t *p) {return ++allocation==fail_at?NULL:lv_label_create(p);}
static void header_ui_create(lv_obj_t *p) {assert(p);++headers;}
static void header_ui_create_snapshot(lv_obj_t *p) {assert(p);++headers;}
void ui_chrome_compose_title(char *out,size_t len,const char *title) {snprintf(out,len,"%s",title);}
static lv_obj_t *control_skin_hint_create(lv_obj_t *p,const char *text) {(void)text;return fail_hint?NULL:lv_obj_create(p);}
#define lv_obj_create fault_obj_create
#define lv_label_create fault_label_create
"""
for signature in ('lv_obj_t *ui_chrome_screen_create(', 'lv_obj_t *ui_chrome_light_title(', 'static lv_obj_t *make_header_container(', 'lv_obj_t *ui_chrome_header(', 'lv_obj_t *ui_chrome_header_overlay(', 'lv_obj_t *ui_chrome_footer(', 'void ui_chrome_footer_set_text('):code+=function(signature)
code+=r"""
#undef lv_obj_create
#undef lv_label_create
int main(void) {
 lv_init();lv_display_create(240,320);lv_obj_t *root=lv_obj_create(NULL);
 fail_at=1;allocation=0;assert(!ui_chrome_screen_create());
 allocation=0;assert(!ui_chrome_header(root,"Title",NULL)&&headers==0);
 allocation=0;assert(!ui_chrome_header_overlay(root,"Title",NULL)&&headers==0);
 allocation=0;assert(!ui_chrome_light_title(root,"Title"));
 for(unsigned i=1;i<=2;++i){fail_at=i;allocation=0;assert(!ui_chrome_footer(root,"BACK"));assert(lv_obj_get_child_count(root)==0);}
 fail_at=0;fail_hint=true;assert(!ui_chrome_footer(root,"BACK"));assert(lv_obj_get_child_count(root)==0);fail_hint=false;lv_obj_t *footer=ui_chrome_footer(root,"BACK");assert(footer);lv_obj_t *old=lv_obj_get_child(footer,1);assert(old);
 fail_hint=true;ui_chrome_footer_set_text(footer,"OK select");assert(lv_obj_get_child(footer,1)==old);assert(!strcmp(lv_label_get_text(lv_obj_get_child(footer,0)),"BACK"));
 fail_hint=false;ui_chrome_footer_set_text(footer,"OK select");assert(lv_obj_get_child_count(footer)==2);assert(!strcmp(lv_label_get_text(lv_obj_get_child(footer,0)),"OK select"));
 lv_obj_delete(root);
 puts("PASS: chrome screen/header/title/footer allocation failure and preserved footer on failed replacement");
}
"""
(WORK/"test.c").write_text(NOTICE+code)
cmd=["cc","-std=gnu11","-fsanitize=address,undefined","-fno-sanitize-recover=all","-DLV_CONF_INCLUDE_SIMPLE","-DLV_KCONFIG_IGNORE"]
for folder in (WORK,BASE,UI/"include",UI/"components/chrome/include",ROOT/"firmware_p4/managed_components/lvgl__lvgl"):cmd += ["-I"+str(folder)]
cmd += [str(WORK/"test.c"),str(BASE/"build/lvgl-build/lib/liblvgl.a"),"-lm","-o",str(WORK/"test")]
subprocess.run(cmd,check=True,timeout=60)
subprocess.run([str(WORK/"test")],check=True,timeout=30)
