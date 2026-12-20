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


"""Shared menus retain valid rows and unwind partial construction failures."""
from pathlib import Path
import subprocess, sys
ROOT=Path(__file__).resolve().parents[3]
fixture=Path(__file__).with_name('test_subghz_presets_ui.py').read_text()
exec(fixture[:fixture.index('for path in (UI /')].replace('subghz-presets','menu-allocation'))
code+=r'''
static unsigned allocation,fail_at;
static bool fail(void){return ++allocation==fail_at;}
static lv_obj_t *fault_obj(lv_obj_t *p){return fail()?NULL:lv_obj_create(p);}
static lv_obj_t *fault_label(lv_obj_t *p){return fail()?NULL:lv_label_create(p);}
static lv_obj_t *fault_image(lv_obj_t *p){return fail()?NULL:lv_image_create(p);}
static lv_obj_t *fault_footer(lv_obj_t *p,const char *s){return fail()?NULL:ui_chrome_footer(p,s);}
#define lv_obj_create fault_obj
#define lv_label_create fault_label
#define lv_image_create fault_image
#define ui_chrome_footer fault_footer
'''
for path in (UI/'components/button/control_glyphs.c',UI/'components/button/control_skin_ui.c',
             UI/'components/scroll/ui_scroll.c',UI/'components/file_icon/file_icon_ui.c',
             UI/'components/list/ui_list.c',UI/'components/toggle/toggle_ui.c',
             UI/'components/intensity_bar/intensity_bar_ui.c',UI/'components/menu_component/menu_component_ui.c'):
 code+=f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code+=r'''
#undef lv_obj_create
#undef lv_label_create
#undef lv_image_create
#undef ui_chrome_footer
static lv_obj_t *add(menu_component_t *menu,unsigned kind){
 if(kind==0)return menu_component_add_item(menu,NULL,"Item");
 if(kind==1)return menu_component_add_selector(menu,NULL,"Selector","Value");
 if(kind==2)return menu_component_add_toggle(menu,NULL,"Toggle",true);
 return menu_component_add_intensity(menu,NULL,"Level",3);
}
int main(void){
 lv_init();lv_display_create(240,320);lv_obj_t *root=lv_obj_create(NULL);lv_screen_load(root);
 unsigned total=0;
 for(unsigned failure=0;failure<=total;++failure){
  allocation=0;fail_at=failure;gradient_count=0;
  menu_component_t menu=menu_component_create(root,"Test",NULL);
  if(!failure){assert(menu.screen);total=allocation;lv_obj_delete(menu.screen);}
  else {assert(!menu.screen&&!menu.items_cont&&!menu.footer&&!menu.title_bar);assert(!add(&menu,0));}
  assert(lv_obj_get_child_count(root)==0);
 }
 for(unsigned kind=0;kind<4;++kind)for(unsigned existing=0;existing<2;++existing){
  total=0;
  for(unsigned failure=0;failure<=total;++failure){
   fail_at=0;allocation=0;gradient_count=0;
   menu_component_t menu=menu_component_create(root,"Test",NULL);assert(menu.screen);
   lv_obj_t *first=NULL;if(existing){first=add(&menu,0);assert(first);}
   allocation=0;fail_at=failure;lv_obj_t *row=add(&menu,kind);
   if(!failure){assert(row);total=allocation;assert(menu.item_count==existing+1);}
   else {
    assert(!row&&menu.item_count==existing);assert(lv_obj_get_child_count(menu.items_cont)==existing);
    if(existing)assert(menu.items[0]==first);
    fail_at=0;assert(add(&menu,kind));assert(menu.item_count==existing+1);
    assert(lv_obj_get_event_count(menu.screen)==2);
   }
   lv_obj_delete(menu.screen);assert(!s_rotation_menu&&lv_obj_get_child_count(root)==0);
  }
 }
 for(unsigned theme=0;theme<3;++theme){
  current_theme.border_accent=lv_color_hex(0x834EC6);
  current_theme.border_selected=lv_color_hex(theme==0?0x00E676:theme==1?0xFFAC00:0x000000);
  gradient_count=0;fail_at=0;menu_component_t menu=menu_component_create(root,"Selection",NULL);
  lv_obj_t *first=add(&menu,0),*second=add(&menu,1);assert(first&&second);
  assert(lv_obj_get_child_count(first)==1);assert(lv_obj_check_type(lv_obj_get_child(first,0),&lv_label_class));
  assert(lv_color_eq(lv_obj_get_style_border_color(first,0),current_theme.border_selected));
  menu_component_next(&menu);
  assert(lv_color_eq(lv_obj_get_style_border_color(first,0),current_theme.border_accent));
  assert(lv_color_eq(lv_obj_get_style_border_color(second,0),current_theme.border_selected));
  current_theme.border_selected=lv_color_hex(0x223344);menu_component_select(&menu,1);
  assert(lv_color_eq(lv_obj_get_style_border_color(second,0),current_theme.border_selected));
  lv_obj_delete(menu.screen);
 }
 puts("PASS: shared menu/root/footer and row/selector/toggle/intensity failures, stable existing rows, successful retry and single rotation ownership");
}
'''
test=WORK/'test.c';test.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(WORK),'-I'+str(BASE)]
for folder in ('components/menu_component','components/toggle','components/intensity_bar','components/button','components/file_icon'):
 command+=['-I'+str(UI/folder/'include')]
command+=['-I'+str(UI/'include'),'-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(test),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
