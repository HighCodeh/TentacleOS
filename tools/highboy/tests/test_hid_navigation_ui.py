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

"""Render real coverflow/HID widgets with LVGL; hardware/status sources are fixtures."""
from pathlib import Path
import importlib.util
import json
import os
import re
import subprocess
import sys

from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "firmware_p4/components/Applications/ui"
BASE = Path(sys.argv[1]).resolve()
WORK = BASE / "hid-navigation"
WORK.mkdir(parents=True, exist_ok=True)
NOTICE = (UI / "screens/hid/hid_menu_ui.c").read_text().split("#include", 1)[0]


def write(name, text):
    path = WORK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(NOTICE + "#pragma once\n" + text)


for name in ("st7789.h", "assets_manager.h", "led_control.h", "ui_manager.h",
             "header_ui.h", "bluetooth_service.h", "favorites.h", "home_ui.h",
             "lv_port_indev.h", "tos_config.h", "haptic.h", "ui_feedback.h"):
    write(name, "")
write("esp_err.h", """typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
""")
write("esp_attr.h", "#define EXT_RAM_BSS_ATTR\n")
write("esp_log.h", """#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
""")
write("esp_heap_caps.h", """#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void *heap_caps_calloc(size_t n,size_t size,int caps){
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));return calloc(n,size);
}
static void heap_caps_free(void *p){free(p);}
""")
# Reuse the production perspective transform and original artwork, without hardware/filesystem fakes.
spec = importlib.util.spec_from_file_location("rotate", ROOT / "tools/png_to_bin/generate_rotated_frames.py")
rotate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rotate)
menu_source = (UI / "screens/menu/menu_ui.c").read_text()
paths = sorted(set(re.findall(r'"(/assets/(?:frames|icons)/[^"\n]+\.bin)"', menu_source)) | {"/assets/icons/usb.bin"})
assets = []
for index, path in enumerate(paths):
    png = ROOT / "firmware_p4" / path.lstrip("/")
    png = png.with_suffix(".png")
    match = re.search(r"_frame_([12])$", png.stem)
    image = Image.open(Path(str(png).replace("_frame_" + match[1], "_frame_0")) if match else png).convert("RGBA")
    if match:
        image = rotate.rotate_y_3d(image, 30 if match[1] == "1" else -30)
    pixels = image.tobytes("raw", "BGRA")
    raw = WORK / f"asset-{index}.raw"
    raw.write_bytes(pixels)
    raw.with_suffix(".raw.license").write_text(NOTICE)
    assets.append(f'{{"{path}","{raw.name}",{image.width},{image.height},{{0}}}}')
manager = (UI / "include/ui_manager.h").read_text()
a = manager.index("typedef enum {")
b = manager.index("} screen_id_t;", a) + len("} screen_id_t;")
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "ui_theme.h"
#include "ui_metrics.h"
#include "ui_chrome.h"
#include "esp_heap_caps.h"
ui_theme_t current_theme;
""" + manager[a:b] + r"""
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE};
enum {INPUT_BTN_OK,INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT};
typedef struct {int action,button;} input_event_t;
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
static void (*handler)(const input_event_t *,void *);
static screen_id_t current_screen,last_screen;
static unsigned transitions,errors;
static void ui_input_set_screen_handler(void (*cb)(const input_event_t *,void *),void *ctx){assert(!ctx);handler=cb;}
static screen_id_t ui_current_screen(void){return current_screen;}
static void ui_switch_screen(screen_id_t screen){last_screen=current_screen=screen;transitions++;}
static void ui_feedback(int value){assert(value==UI_FB_NAV||value==UI_FB_SELECT);}
static void led_signal_error(void){errors++;}
static void clear_slot(lv_event_t *event){lv_obj_t **slot=lv_event_get_user_data(event);if(*slot==lv_event_get_target(event))*slot=NULL;}
static void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *root){*slot=root;lv_obj_add_event_cb(root,clear_slot,LV_EVENT_DELETE,slot);lv_screen_load(root);}
static void header_ui_create(lv_obj_t *parent){(void)parent;}
static void header_ui_create_snapshot(lv_obj_t *parent){(void)parent;}
static bool pins[SCREEN_COUNT];
static bool favorites_is(screen_id_t id){return pins[id];}
static void favorites_toggle(screen_id_t id){pins[id]=!pins[id];}
static void haptic_stop(void){}
static int haptic_feedback(unsigned duration){assert(duration==70);return 0;}
static struct {bool vibration;} g_config_system;
static lv_group_t *main_group;
static struct {const char *path,*file;unsigned w,h;lv_image_dsc_t image;} assets[]={
""" + ",\n".join(assets) + r"""
};
static lv_image_dsc_t *assets_get(const char *path){
 for(unsigned i=0;i<sizeof(assets)/sizeof(assets[0]);i++)if(!strcmp(path,assets[i].path)){
  lv_image_dsc_t *image=&assets[i].image;
  if(!image->data){
   image->header.magic=LV_IMAGE_HEADER_MAGIC;image->header.cf=LV_COLOR_FORMAT_ARGB8888;
   image->header.w=assets[i].w;image->header.h=assets[i].h;image->header.stride=assets[i].w*4;
   image->data_size=assets[i].w*assets[i].h*4;image->data=malloc(image->data_size);assert(image->data);
   FILE *file=fopen(assets[i].file,"rb");assert(file);assert(fread((void*)image->data,1,image->data_size,file)==image->data_size);assert(!fclose(file));
  }
  return image;
 }
 return NULL;
}
"""
for name in ("components/button/control_glyphs.c", "components/button/control_skin_ui.c",
             "components/scroll/ui_scroll.c", "components/file_icon/file_icon_ui.c",
             "components/list/ui_list.c", "components/toggle/toggle_ui.c",
             "components/intensity_bar/intensity_bar_ui.c", "components/chrome/ui_chrome.c",
             "components/menu_component/menu_component_ui.c", "components/carousel/ui_carousel.c"):
    path = UI / name
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code += r"""
static unsigned fail_at,allocation;
static bool fail(void){return ++allocation==fail_at;}
static lv_obj_t *fault_root(void){return fail()?NULL:ui_chrome_screen_create();}
static menu_component_t fault_menu(lv_obj_t *p,const char *title,const char *icon){
 return fail()?(menu_component_t){0}:menu_component_create(p,title,icon);
}
static lv_obj_t *fault_row(menu_component_t *menu,const char *icon,const char *title){
 return fail()?NULL:menu_component_add_item(menu,icon,title);
}
static lv_event_dsc_t *fault_event(lv_obj_t *obj,lv_event_cb_t cb,lv_event_code_t code,void *data){
 return fail()?NULL:lv_obj_add_event_cb(obj,cb,code,data);
}
#define ui_chrome_screen_create fault_root
#define menu_component_create fault_menu
#define menu_component_add_item fault_row
#define lv_obj_add_event_cb fault_event
"""
code += f'#include "{UI / "screens/hid/hid_menu_ui.c"}"\n'
code += r"""
#undef ui_chrome_screen_create
#undef menu_component_create
#undef menu_component_add_item
#undef lv_obj_add_event_cb
#define s_screen coverflow_screen
#define TAG coverflow_tag
"""
code += f'#include "{UI / "screens/menu/menu_ui.c"}"\n'
theme = (UI / "ui_theme.c").read_text()
start = theme.index("static void clear_image_cache(void)")
end = theme.index("static uint32_t hex_to_int", start)
code += "\n" + "\n".join(re.findall(r"^#define THEME_(?:TEXT_MIN_LUMINANCE|SECONDARY_TEXT_COLOR) .*$", theme, re.M)) + "\n" + theme[start:end]
palette = json.loads((ROOT / "firmware_p4/assets/config/screen/screen_themes.conf").read_text())
colors = []
for theme in palette.values():
    colors.append("{" + ",".join(f".{key}=lv_color_hex({value})" for key, value in theme.items() if key != "icon_coverflow") + ",.text_secondary=lv_color_hex(0xaaaaaa)}")
badusb = (UI / "screens/badusb/badusb_menu_ui.c").read_text()
start = badusb.index("static void input_view_list(")
end = badusb.index("static void input_view_payloads(", start)
code += "\n#undef s_screen\n#undef TAG\n"
code += "\n".join(re.findall(r"^#define IDX_.*$", badusb, re.M)) + "\n"
code += r"""
enum {VIEW_PAYLOADS,VIEW_RUNNING,VIEW_LAYOUT,VIEW_TARGET,VIEW_STATUS};
static int s_view,s_pl_count,s_payload_sel;
static char s_run_path[256],s_pl_path[1][256];
static bool s_run_is_asset,s_pl_is_asset[1];
static size_t fixture_strlcpy(char *out,const char *in,size_t size){
 size_t len=strlen(in);if(size){size_t n=len<size?len:size-1;memcpy(out,in,n);out[n]=0;}return len;
}
#define strlcpy fixture_strlcpy
static void scan_payloads(void){assert(!"Unexpected payload scan in navigation fixture");}
static void build_screen(void){assert(!"Unexpected payload screen in navigation fixture");}
""" + badusb[start:end] + "\n#undef strlcpy\n"
code += r"""
#undef s_screen
#undef TAG
static void key(int action,int button){input_event_t event={action,button};assert(handler);handler(&event,NULL);}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b){(void)a;(void)b;lv_display_flush_ready(d);}
static void snapshot(lv_obj_t *root,const char *name,unsigned wide,unsigned palette_index){
 lv_obj_update_layout(root);lv_draw_buf_t *shot=lv_snapshot_take(root,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[80];snprintf(path,sizeof(path),"%s-%u-%u.ppm",name,wide,palette_index);FILE *file=fopen(path,"wb");assert(file);
 fprintf(file,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;y++)for(unsigned x=0;x<shot->header.w;x++){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,file)==3);
 }
 assert(!fclose(file));lv_draw_buf_destroy(shot);
}
static void inside(lv_obj_t *child,lv_obj_t *parent){
 lv_area_t a,b;lv_obj_get_coords(child,&a);lv_obj_get_coords(parent,&b);
 assert(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2);
}
static void name_and_arrows(lv_obj_t *root,lv_obj_t *label,unsigned children){
 lv_obj_update_layout(root);inside(label,root);
 assert(strstr(lv_label_get_text(label),LV_SYMBOL_LEFT "   HID   " LV_SYMBOL_RIGHT));
 assert(lv_obj_get_child_count(root)==children);
 lv_area_t label_area;lv_obj_get_coords(label,&label_area);
 for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
  lv_obj_t *child=lv_obj_get_child(root,i);if(lv_obj_has_flag(child,LV_OBJ_FLAG_HIDDEN))continue;
  lv_area_t area;lv_obj_get_coords(child,&area);assert(area.y1<=label_area.y2);
 }
}
int main(void){
 _Static_assert(SCREEN_HID_MENU==32,"Existing favorites retain their category ID");
 _Static_assert(SCREEN_BADUSB_MENU==SCREEN_C5_UPDATE+1,"Child ID must be appended");
 lv_init();lv_display_t *display=lv_display_create(240,320);static uint8_t buffer[320*40*4];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(display,flush);
 unsigned hid=0;while(hid<MENU_ITEM_COUNT&&menu_ui_catalog_target(hid)!=SCREEN_HID_MENU)hid++;
 assert(hid<MENU_ITEM_COUNT&&!strcmp(menu_ui_catalog_name(hid),"HID"));s_selected=hid;
 unsigned rfid=MENU_ITEM_COUNT;
 for(unsigned i=0;i<MENU_ITEM_COUNT;i++)if(menu_ui_catalog_target(i)==SCREEN_RFID_MENU){
  assert(rfid==MENU_ITEM_COUNT);rfid=i;
 }
 assert(rfid<MENU_ITEM_COUNT&&!strcmp(menu_ui_catalog_name(rfid),"RFID"));
 for(unsigned wide=0;wide<2;wide++)for(unsigned palette_index=0;palette_index<2;palette_index++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme=palette_index == 0 ? (ui_theme_t)""" + colors[0] + " : (ui_theme_t)" + colors[1] + ";" + r"""
  apply_black_background();current_screen=SCREEN_MENU;
  s_selected=rfid;ui_menu_open();
  unsigned entered=transitions;
  assert(!pins[SCREEN_RFID_MENU]);
  lv_obj_send_event(coverflow_screen,LV_EVENT_LONG_PRESSED,NULL);
  assert(pins[SCREEN_RFID_MENU]&&transitions==entered);
  lv_obj_update_layout(coverflow_screen);inside(s_label,coverflow_screen);
  assert(strstr(lv_label_get_text(s_label),LV_SYMBOL_LEFT "   RFID   " LV_SYMBOL_RIGHT));
  snapshot(coverflow_screen,"rfid-entry",wide,palette_index);
  lv_obj_send_event(coverflow_screen,LV_EVENT_SHORT_CLICKED,NULL);
  assert(last_screen==SCREEN_RFID_MENU&&transitions==entered+1);
  ui_menu_close();lv_obj_delete(coverflow_screen);
  current_screen=SCREEN_MENU;ui_menu_open();
  assert(s_selected==rfid&&pins[SCREEN_RFID_MENU]);
  lv_obj_send_event(coverflow_screen,LV_EVENT_LONG_PRESSED,NULL);
  assert(!pins[SCREEN_RFID_MENU]&&transitions==entered+1);
  ui_menu_close();lv_obj_delete(coverflow_screen);
  s_selected=hid;ui_menu_open();ui_menu_close();
  name_and_arrows(coverflow_screen,s_label,MENU_ITEM_COUNT*2+2);
  snapshot(coverflow_screen,"coverflow",wide,palette_index);
  lv_obj_send_event(coverflow_screen,LV_EVENT_SHORT_CLICKED,NULL);assert(last_screen==SCREEN_HID_MENU);
  hid_menu_ui_open();lv_obj_update_layout(s_screen);
  assert(s_is_ready&&s_menu.item_count==2&&menu_component_get_selected(&s_menu)==0);
  inside(s_menu.items[0],s_menu.items_cont);inside(s_menu.footer,s_screen);
  assert(lv_obj_has_flag(s_menu.items[0],LV_OBJ_FLAG_CLICKABLE));
  for(unsigned i=0;i<lv_obj_get_child_count(s_menu.items[0]);i++)inside(lv_obj_get_child(s_menu.items[0],i),s_menu.items[0]);assert(lv_obj_get_scroll_top(s_menu.items_cont)==0&&lv_obj_get_scroll_bottom(s_menu.items_cont)<=0);
  ui_scroll_move(s_menu.items_cont,1000);assert(lv_obj_get_scroll_top(s_menu.items_cont)==0);
  snapshot(s_screen,"hid",wide,palette_index);
  unsigned before=transitions;key(INPUT_ACTION_REPEAT,INPUT_BTN_OK);key(INPUT_ACTION_RELEASE,INPUT_BTN_OK);
  key(INPUT_ACTION_PRESS,INPUT_BTN_DOWN);key(INPUT_ACTION_PRESS,INPUT_BTN_UP);assert(transitions==before);
  key(INPUT_ACTION_PRESS,INPUT_BTN_OK);assert(last_screen==SCREEN_BADUSB_MENU);
  input_event_t back={INPUT_ACTION_PRESS,INPUT_BTN_BACK};input_view_list(&back,true,false);assert(last_screen==SCREEN_HID_MENU);
  current_screen=SCREEN_BADUSB_MENU;before=transitions;
  lv_obj_send_event(s_menu.items[0],LV_EVENT_SHORT_CLICKED,NULL);assert(transitions==before);
  current_screen=SCREEN_HID_MENU;lv_obj_send_event(s_menu.items[0],LV_EVENT_SHORT_CLICKED,NULL);assert(last_screen==SCREEN_BADUSB_MENU);
  current_screen=SCREEN_HID_MENU;key(INPUT_ACTION_PRESS,INPUT_BTN_DOWN);key(INPUT_ACTION_PRESS,INPUT_BTN_OK);assert(last_screen==SCREEN_AUTHENTICATION);
  current_screen=SCREEN_HID_MENU;key(INPUT_ACTION_PRESS,INPUT_BTN_BACK);assert(last_screen==SCREEN_MENU);
  lv_obj_delete(s_screen);assert(!s_screen);lv_obj_delete(coverflow_screen);assert(!coverflow_screen);
 }
 lv_display_set_resolution(display,240,320);current_theme.text_main=lv_color_hex(0xffffff);
 menu_ui_preview_t *preview=menu_ui_preview_create();assert(preview&&menu_ui_preview_select(preview,hid));
 name_and_arrows(preview->root,preview->label,UI_CAROUSEL_SLOTS*2+2);assert(!menu_ui_preview_select(preview,MENU_ITEM_COUNT));
 lv_screen_load(preview->root);snapshot(preview->root,"preview",0,0);menu_ui_preview_destroy(preview);
 for(unsigned failure=1;failure<=4;failure++){
  allocation=0;fail_at=failure;current_screen=SCREEN_HID_MENU;unsigned before=errors;hid_menu_ui_open();assert(!s_is_ready&&errors==before+1);
  before=transitions;key(INPUT_ACTION_PRESS,INPUT_BTN_OK);assert(transitions==before);key(INPUT_ACTION_PRESS,INPUT_BTN_BACK);assert(last_screen==SCREEN_MENU);
  fail_at=0;current_screen=SCREEN_HID_MENU;hid_menu_ui_open();assert(s_is_ready);lv_obj_delete(s_screen);assert(!s_screen);
 }
 for(unsigned i=0;i<20;i++){
  current_screen=SCREEN_HID_MENU;hid_menu_ui_open();assert(s_is_ready);lv_obj_t *old=s_screen;
  lv_obj_t *replacement=lv_obj_create(NULL);ui_screen_load_owned(&s_screen,replacement);
  lv_obj_delete(old);assert(s_screen==replacement);lv_obj_delete(replacement);assert(!s_screen);
 }
 lv_deinit();for(unsigned i=0;i<sizeof(assets)/sizeof(assets[0]);i++)free((void*)assets[i].image.data);
 puts("PASS: native coverflow/preview without dots; HID button/touch/BACK, stable IDs, themes/orientations, allocation failures and repeated/delayed cleanup");
}
"""
source = WORK / "test.c"
source.write_text(NOTICE + code)
cmd = [os.environ.get("CC", "cc"), "-std=gnu11", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
       "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_KCONFIG_IGNORE", "-I" + str(WORK), "-I" + str(BASE), "-I" + str(UI / "include")]
for folder in ("menu_component", "toggle", "intensity_bar", "button", "file_icon", "chrome"):
    cmd += ["-I" + str(UI / "components" / folder / "include")]
for folder in ("hid", "menu"):
    cmd += ["-I" + str(UI / "screens" / folder / "include")]
cmd += ["-I" + str(ROOT / "firmware_p4/managed_components/lvgl__lvgl"),
        "-I" + str(ROOT / "firmware_p4/managed_components/lvgl__lvgl/src"), str(source),
        str(BASE / "build/lvgl-build/lib/liblvgl.a"), "-lm", "-o", str(WORK / "test")]
subprocess.run(cmd, check=True, timeout=60)
subprocess.run([str(WORK / "test")], cwd=WORK, check=True, timeout=30)
for path in WORK.glob("*.ppm"):
    path.with_suffix(".ppm.license").write_text(NOTICE)
    Image.open(path).save(path.with_suffix(".png"))
    path.with_suffix(".png.license").write_text(NOTICE)
print("Native render evidence:", WORK)
