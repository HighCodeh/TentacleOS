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

"""Render the actual LoRa Nodes view and exercise live identity/navigation with fake RF observations."""
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[3]
UI=ROOT/'firmware_p4/components/Applications/ui'
LORA=ROOT/'firmware_p4/components/Applications/LoRa'
BASE=Path(sys.argv[1]).resolve()
WORK=BASE/'lora-nodes'
WORK.mkdir(parents=True,exist_ok=True)
NOTICE=(UI/'screens/lora/lora_nodes_ui.c').read_text().split('#include',1)[0]
for name in ('ui_chrome.h','ui_metrics.h','ui_theme.h','ui_feedback.h','input_manager.h'):
    (WORK/name).write_text(NOTICE+'#pragma once\n')
(WORK/'esp_attr.h').write_text(NOTICE+'#define EXT_RAM_BSS_ATTR\n')
(WORK/'esp_log.h').write_text(NOTICE+'#define ESP_LOGE(tag, ...) ((void)(tag))\n')
(WORK/'esp_err.h').write_text(NOTICE+"""#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FOUND 0x105
""")
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "lora_session.h"
#define UI_CHROME_HEADER_H 42
#define UI_CHROME_FOOTER_H 32
#define UI_FB_NAV 1
#define UI_FB_SELECT 2
enum {INPUT_ACTION_PRESS,INPUT_ACTION_REPEAT,INPUT_ACTION_RELEASE,INPUT_ACTION_LONG_PRESS};
enum {INPUT_BTN_BACK,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_LEFT,INPUT_BTN_RIGHT,INPUT_BTN_OK};
typedef struct {int button,action;} input_event_t;
static struct {lv_color_t icon_info,icon_coverflow,screen_base,bg_primary,bg_secondary,text_main,text_secondary,border_accent,border_selected,border_inactive,bg_item_top,bg_item_bot;} current_theme;
static int ui_screen_w(void){return lv_display_get_horizontal_resolution(NULL);}
static int ui_screen_h(void){return lv_display_get_vertical_resolution(NULL);}
static void ui_feedback(int event){(void)event;}
static lora_node_t fixtures[LORA_NODE_CAPACITY];
static uint16_t fixture_count;
static bool unavailable,mutating;
esp_err_t lora_session_nodes_snapshot(uint16_t index,lora_node_t *out,uint16_t *count){
 *count=fixture_count;
 if(unavailable)return ESP_ERR_TIMEOUT;
 if(!out)return ESP_OK;
 if(index>=fixture_count)return ESP_ERR_NOT_FOUND;
 *out=fixtures[index];if(mutating&&index==1)--*count;return ESP_OK;
}
'''
def function(source, signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
# Render the same header widgets/assets with explicit, simulated status readings.
header = (UI / "components/header/header_ui.c").read_text()
code += "\n#define LCD_V_RES 320\n"
code += "\n".join(line for line in header.splitlines() if line.startswith(
    ("#define HEADER_HEIGHT", "#define HEADER_ACTIVE_TINT_HEX", "#define BATTERY_"))) + "\n"
code += r'''
static lv_font_t *inter_font;
static lv_image_dsc_t *wifi_dscs[4], *battery_dscs[BATTERY_FRAME_COUNT];
static const char *wifi_paths[]={"wifi_icon_0","wifi_icon_1","wifi_icon_2","wifi_icon_3"};
static const char *battery_paths[]={"battery_1","battery_2","battery_3","battery_4"};
static bool s_sd_mounted=true;
static struct {bool enabled;} g_config_wifi={true},g_config_ble={true};
static bool bluetooth_service_is_running_cached(void){return false;}
static bool bluetooth_visible(void){return false;}
static bool wifi_service_is_active(void){return true;}
static bool wifi_service_is_connected(void){return true;}
typedef struct {bool valid,present,charging,vbus_present,is_soc_estimated;int soc;} battery_snapshot_t;
static bool battery_service_get(battery_snapshot_t *out){*out=(battery_snapshot_t){.valid=true,.present=true,.soc=76};return true;}
static battery_snapshot_t battery_display_snapshot(void){battery_snapshot_t out; battery_service_get(&out); return out;}
static bool sys_time_format_local(char *out,size_t n,const char *fmt){(void)fmt;snprintf(out,n,"12:30");return true;}
static void *font_open(lv_fs_drv_t *drv,const char *path,lv_fs_mode_t mode){(void)drv;(void)mode;return fopen(path,"rb");}
static lv_fs_res_t font_close(lv_fs_drv_t *drv,void *file){(void)drv;return fclose(file)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_read(lv_fs_drv_t *drv,void *file,void *buffer,uint32_t count,uint32_t *read){(void)drv;*read=fread(buffer,1,count,file);return ferror(file)?LV_FS_RES_UNKNOWN:LV_FS_RES_OK;}
static lv_fs_res_t font_seek(lv_fs_drv_t *drv,void *file,uint32_t position,lv_fs_whence_t origin){(void)drv;return fseek(file,position,origin==LV_FS_SEEK_SET?SEEK_SET:origin==LV_FS_SEEK_CUR?SEEK_CUR:SEEK_END)==0?LV_FS_RES_OK:LV_FS_RES_UNKNOWN;}
static lv_fs_res_t font_tell(lv_fs_drv_t *drv,void *file,uint32_t *position){(void)drv;long n=ftell(file);if(n<0)return LV_FS_RES_UNKNOWN;*position=n;return LV_FS_RES_OK;}
static void font_fs_init(void){static lv_fs_drv_t drv;lv_fs_drv_init(&drv);drv.letter='A';drv.open_cb=font_open;drv.close_cb=font_close;drv.read_cb=font_read;drv.seek_cb=font_seek;drv.tell_cb=font_tell;lv_fs_drv_register(&drv);}
'''
from PIL import Image
import json
asset_names = [f"wifi_icon_{i}" for i in range(4)] + [f"battery_{i}" for i in range(1, 5)]
for i, name in enumerate(asset_names):
    asset = Image.open(ROOT / "firmware_p4/assets/icons" / (name + ".png")).convert("RGBA")
    pixels = asset.tobytes("raw", "BGRA")
    code += f"static const uint8_t header_pixels_{i}[]={{" + ",".join(map(str, pixels)) + "};\n"
    code += f"static lv_image_dsc_t header_asset_{i}={{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,.w={asset.width},.h={asset.height},.stride={asset.width * 4}}},.data_size={len(pixels)},.data=header_pixels_{i}}};\n"
code += "static lv_image_dsc_t *assets_get(const char *path){\n"
for i, name in enumerate(asset_names):
    code += f'if(strstr(path,"{name}"))return &header_asset_{i};\n'
code += "return NULL;}\n"
for signature in ("static void apply_active_tint(", "static void header_set_clock_label(",
                  "static int battery_level_frame(", "static void battery_charge_anim_cb(",
                  "static void battery_render(", "static lv_obj_t *battery_cluster_create(",
                  "void header_ui_attach_status_snapshot(", "void header_ui_create_snapshot("):
    part = function(header, signature)
    part = part.replace('"A:assets/fonts/Inter.bin"', json.dumps("A:" + str(ROOT / "firmware_p4/assets/fonts/Inter.bin")))
    code += part
code += "static bool s_status_enabled=false;\nstatic void header_ui_create(lv_obj_t *root){header_ui_create_snapshot(root); }\n"
code += "static void ui_chrome_compose_title(char *out,size_t n,const char *title){snprintf(out,n,\"%s\",title); }\n"
chrome = (UI / "components/chrome/ui_chrome.c").read_text()
code += '\n#include "esp_log.h"\n'
for signature in ("lv_obj_t *ui_chrome_light_title(", "static lv_obj_t *make_header_container(", "lv_obj_t *ui_chrome_header("):
    code += function(chrome, signature).replace("TAG", '"UI_CHROME"')
code += '\n#include "esp_log.h"\n#include "src/misc/cache/instance/lv_image_cache.h"\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define heap_caps_calloc(n, size, caps) calloc(n, size)\n'
code += "#define GRADIENT_TILE_W" + (UI / "components/chrome/ui_chrome.c").read_text().split("#define GRADIENT_TILE_W", 1)[1]
code += f'\n#define TAG control_skin_tag\n#include "{UI / "components/button/control_skin_ui.c"}"\n#undef TAG\n'
code += f'\n#include "{UI / "screens/lora/lora_nodes_ui.c"}"\n'
code += r'''
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *buffer){lv_display_flush_ready(display);}
static bool press(int button){return lora_nodes_ui_input(&(input_event_t){.button=button,.action=INPUT_ACTION_PRESS});}
static void within_impl(lv_obj_t *object,lv_obj_t *parent,int line){
 lv_area_t a,b;lv_obj_get_coords(object,&a);lv_obj_get_coords(parent,&b);
 if(!(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2))fprintf(stderr,"bounds at %d: %d,%d..%d,%d parent %d,%d..%d,%d text=%s\n",line,a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2,lv_obj_check_type(object,&lv_label_class)?lv_label_get_text(object):"object");
 assert(a.x1>=b.x1&&a.x2<=b.x2&&a.y1>=b.y1&&a.y2<=b.y2);
}
#define within(obj,parent) within_impl(obj,parent,__LINE__)
static void check(lv_obj_t *root){
 lv_obj_update_layout(root);
 within(s_summary,root);within(s_empty,root);
 for(unsigned i=0;i<s_visible;i++){
  within(s_rows[i],s_list);within(s_names[i],s_rows[i]);within(s_meta[i],s_rows[i]);within(s_states[i],s_rows[i]);
  lv_area_t a,b;lv_obj_get_coords(s_meta[i],&a);lv_obj_get_coords(s_states[i],&b);assert(a.x2<b.x1);
 }
 for(unsigned i=0;i<4;i++)within(s_values[i],lv_obj_get_parent(s_values[i]));
 within(s_detail_name,s_detail);within(s_detail_note,s_detail);
 if(s_is_map&&!s_is_detail){
  within(s_map,root);within(s_map_graph,s_map);within(s_map_self,s_map_graph);
  within(s_map_name,lv_obj_get_parent(s_map_name));within(s_map_meta,lv_obj_get_parent(s_map_meta));
  for(unsigned i=0;i<s_map_slots;i++)if(!lv_obj_has_flag(s_map_pins[i],LV_OBJ_FLAG_HIDDEN)){
   within(s_map_pins[i],s_map_graph);within(s_map_numbers[i],s_map_pins[i]);
   for(unsigned j=0;j<i;j++)if(!lv_obj_has_flag(s_map_pins[j],LV_OBJ_FLAG_HIDDEN)){
    lv_area_t a,b;lv_obj_get_coords(s_map_pins[i],&a);lv_obj_get_coords(s_map_pins[j],&b);
    assert(a.x2<b.x1||b.x2<a.x1||a.y2<b.y1||b.y2<a.y1);
   }
  }
 }
 for(unsigned i=0;i<3;i++)within(s_actions[i].root,root);
}
static void snapshot(lv_obj_t *root,const char *name,unsigned proto,unsigned wide,unsigned theme){
 lv_obj_update_layout(root);lv_refr_now(NULL);lv_draw_buf_t *shot=lv_snapshot_take(root,LV_COLOR_FORMAT_RGB888);assert(shot);
 char path[100];snprintf(path,sizeof(path),"%s-%u-%u-%u.ppm",name,proto,wide,theme);FILE *f=fopen(path,"wb");assert(f);
 fprintf(f,"P6\n%u %u\n255\n",shot->header.w,shot->header.h);
 for(unsigned y=0;y<shot->header.h;y++)for(unsigned x=0;x<shot->header.w;x++){
  uint8_t *p=shot->data+y*shot->header.stride+x*3;uint8_t rgb[]={p[2],p[1],p[0]};assert(fwrite(rgb,1,3,f)==3);
 }fclose(f);lv_draw_buf_destroy(shot);
}
int main(void){
 lv_init();font_fs_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(display,flush);lv_obj_t *blank=lv_screen_active();
 for(unsigned proto=1;proto<=2;proto++)for(unsigned wide=0;wide<2;wide++)for(unsigned theme=0;theme<2;theme++){
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(theme?0xf5f1fa:0x000000);
  current_theme.bg_primary=current_theme.screen_base;
  current_theme.bg_secondary=lv_color_hex(theme?0xede5f5:0x261e32);
  current_theme.text_main=lv_color_hex(theme?0x18082e:0xffffff);
  current_theme.text_secondary=lv_color_hex(theme?0x4c385e:0xaaa0ba);
  current_theme.border_accent=lv_color_hex(theme?0x6a309a:0xb58af5);
  current_theme.border_selected=lv_color_hex(theme?0x007c45:0x00e676);
  current_theme.icon_info=current_theme.text_main;
  current_theme.border_inactive=lv_color_hex(0x333333);
  current_theme.bg_item_top=lv_color_hex(theme?0xf0e7fa:0x210d3d);
  current_theme.bg_item_bot=lv_color_hex(theme?0xd8c6ef:0x0c0618);
  lv_obj_t *root=lv_obj_create(NULL);lv_obj_set_style_pad_all(root,0,0);lv_obj_set_style_border_width(root,0,0);
  lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_color(root,current_theme.screen_base,0);lv_screen_load(root);
  fixture_count=0;unavailable=false;mutating=false;
  lora_nodes_ui_create(root,proto);assert(s_poll&&s_count==0);check(root);snapshot(root,"empty",proto,wide,theme);
  press(INPUT_BTN_LEFT);assert(s_is_map);check(root);snapshot(root,"map-empty",proto,wide,theme);press(INPUT_BTN_LEFT);
  for(unsigned i=0;i<LORA_NODE_CAPACITY;i++){
   fixtures[i]=(lora_node_t){.identity_len=proto==1?4:32,.has_seen=i%3!=2,.seen_age_s=i%3==0?40:1200,
    .has_rf=i%3!=2,.rssi=-120,.snr=-8.5};fixtures[i].identity[0]=0xa1;fixtures[i].identity[3]=i;
   snprintf(fixtures[i].name,32,"%s",i==0?"High Boy Lab":i==1?"Roof relay":i==2?"Saved contact":"Node with a very long name test");
  }
  fixture_count=12;poll(NULL);assert(s_count==12&&s_online==4);check(root);snapshot(root,"list",proto,wide,theme);
  assert(strcmp(lv_label_get_text(s_states[0]),"ONLINE")==0); // Weak RF is still recently observed.
  press(INPUT_BTN_OK);assert(s_is_detail);check(root);snapshot(root,"online",proto,wide,theme);
  assert(strcmp(lv_label_get_text(s_values[3]),"-8.5 dB")==0);press(INPUT_BTN_BACK);
  fixtures[0].seen_age_s=LORA_NODE_RECENT_S;poll(NULL);assert(s_online==3);
  fixtures[0].seen_age_s=0;poll(NULL);assert(s_online==4);
  press(INPUT_BTN_LEFT);assert(s_is_map);check(root);snapshot(root,"map",proto,wide,theme);
  press(INPUT_BTN_OK);assert(s_is_detail);press(INPUT_BTN_BACK);assert(s_is_map&&!s_is_detail);
  for(unsigned i=0;i<8;i++)press(INPUT_BTN_DOWN);check(root);snapshot(root,"map-page",proto,wide,theme);
  for(unsigned i=0;i<8;i++)press(INPUT_BTN_UP);press(INPUT_BTN_LEFT);assert(!s_is_map);
  for(unsigned i=0;i<7;i++)press(INPUT_BTN_DOWN);assert(s_selected==7);check(root);
  lora_node_t temp=fixtures[7];fixtures[7]=fixtures[0];fixtures[0]=temp;poll(NULL);assert(s_selected==0);
  press(INPUT_BTN_OK);assert(s_is_detail&&s_detail_node.identity[3]==7);check(root);snapshot(root,"detail",proto,wide,theme);
  assert(press(INPUT_BTN_BACK)&&!s_is_detail&&s_selected==0);
  press(INPUT_BTN_DOWN);press(INPUT_BTN_DOWN);press(INPUT_BTN_OK);assert(s_is_detail&&!s_detail_node.has_seen);
  check(root);snapshot(root,"unknown",proto,wide,theme);press(INPUT_BTN_BACK);
  unavailable=true;poll(NULL);assert(s_count==12&&s_is_delayed);check(root);snapshot(root,"delayed",proto,wide,theme);
  unavailable=false;mutating=true;poll(NULL);assert(s_is_delayed&&s_count==12);mutating=false;poll(NULL);assert(!s_is_delayed);
  fixture_count=LORA_NODE_CAPACITY;poll(NULL);for(unsigned i=0;i<LORA_NODE_CAPACITY;i++)press(INPUT_BTN_DOWN);
  assert(s_selected==LORA_NODE_CAPACITY-1);check(root);snapshot(root,"last-page",proto,wide,theme);
  press(INPUT_BTN_OK);fixture_count=1;poll(NULL);assert(s_is_detail&&s_is_missing);check(root);snapshot(root,"removed",proto,wide,theme);
  press(INPUT_BTN_BACK);assert(!s_is_detail&&s_selected==0);assert(!press(INPUT_BTN_BACK));
  lora_nodes_ui_close();assert(!s_poll&&!s_root);lora_nodes_ui_close();lv_screen_load(blank);lv_obj_delete(root);
  root=lv_obj_create(NULL);lora_nodes_ui_create(root,proto);assert(s_poll);lv_obj_delete(root);assert(!s_poll&&!s_root);
 }
 puts("PASS: both mesh stacks, weak/recent RF, unknown saved contacts, 150 nodes, stable identity, concurrent refresh retry, list/detail/back, close/delete, portrait/landscape and light/dark themes");
}
'''
source=WORK/'test.c';source.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE']
for folder in (WORK,BASE,UI/'components/button/include',UI/'screens/lora/include',UI/'include',LORA/'session/include',
               ROOT/'firmware_p4/components/Drivers/sx1262/include',ROOT/'firmware_p4/managed_components/lvgl__lvgl'):
    command+=['-I'+str(folder)]
command += [str(source),str(UI/'components/button/control_glyphs.c'),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],cwd=WORK,check=True,timeout=60)
for ppm in WORK.glob('*.ppm'):
    Image.open(ppm).save(ppm.with_suffix('.png'))
    ppm.with_suffix('.png.license').write_text(NOTICE)
    ppm.with_suffix('.ppm.license').write_text(NOTICE)
