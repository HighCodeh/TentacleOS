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


"""Exercise real LoRa config builders and menu layout; fake only persistence/radio state."""
from pathlib import Path
import subprocess, sys
ROOT=Path(__file__).resolve().parents[3]
# Reuse the existing LVGL menu fixture (before its screen-specific test body).
fixture=Path(__file__).with_name('test_subghz_presets_ui.py').read_text()
exec(fixture[:fixture.index('for path in (UI /')].replace('subghz-presets','lora-configs'))
code=code.replace('static void led_signal_error(void) { assert(false); }','static void led_signal_error(void) { ++notices; }')
code=code.replace('(void)type; (void)message; assert(false);','(void)type; (void)message;')
LORA=ROOT/'firmware_p4/components/Applications/LoRa'
for path in (UI/'components/button/control_glyphs.c', UI/'components/button/control_skin_ui.c',
             UI/'components/scroll/ui_scroll.c', UI/'components/file_icon/file_icon_ui.c',
             UI/'components/list/ui_list.c', UI/'components/toggle/toggle_ui.c', UI/'components/intensity_bar/intensity_bar_ui.c',
             UI/'components/menu_component/menu_component_ui.c'):
    code += f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code+=r'''
#include "esp_log.h"
#include "meshcore.h"
#include "meshtastic_presets.h"
#include "meshtastic_regions.h"
#define NOTIFY_LORA 0
#define MT_ROLE_ROUTER 1
#define LORA_PROTO_MESHCORE 1
#define LORA_PROTO_MESHTASTIC 2
static const char *TAG="LORA_CONFIG_TEST";
static lv_obj_t *s_screen;
static menu_component_t s_menu;
static int active=1, save_error;
static unsigned saves;
typedef int lora_proto_t;
#define LORA_PROTO_NONE 0
#define HOME_CHAT_INDEX 0
enum { VIEW_HOME, VIEW_CHAT };
static int s_view, s_proto;
static bool s_chat_follow, keyboard_open;
static unsigned unread;
static bool keyboard_is_open(void) { return keyboard_open; }
static uint16_t lora_notify_ui_unread(int proto) {(void)proto;return unread;}
static int proto_for_sel(int selected) {return selected==0 ? LORA_PROTO_MESHCORE : LORA_PROTO_MESHTASTIC;}

#define MC_CFG_ALERTS 2
static bool alerts_enabled;
static bool lora_notify_ui_enabled(void) { return alerts_enabled; }
static int lora_notify_ui_set_enabled(bool enabled) { ++saves; if(save_error)return save_error; alerts_enabled=enabled;return 0; }
static meshcore_radio_prefs_t stored;
static int mt_selected, mt_region_selected;
static int lora_session_active(void) {return active;}
static int meshcore_load_radio_prefs(meshcore_radio_prefs_t *out) {*out=stored;return 0;}
static int meshcore_save_radio_prefs(const meshcore_radio_prefs_t *prefs) {
 ++saves;if(save_error)return save_error;stored=*prefs;return 0;
}
static mt_region_t mt_region_current(void) {return (mt_region_t)mt_region_selected;}
static mt_preset_t mt_preset_current(void) {return mt_selected;}
static const mt_region_info_t *mt_region_info(mt_region_t id) {(void)id;static const mt_region_info_t r={.name="US"};return &r;}
static const mt_preset_info_t *mt_preset_info(mt_preset_t id) {(void)id;static const mt_preset_info_t p={.name="LONG_FAST"};return &p;}
static int mt_role_current(void) {return 0;}
static int mt_region_count(void) {return 3;}
static int mt_preset_count(void) {return 10;}
static int mt_region_save(mt_region_t id) {++saves;if(save_error)return save_error;mt_region_selected=id;return 0;}
static int mt_preset_save(mt_preset_t id) {++saves;if(save_error)return save_error;mt_selected=id;return 0;}
static void build_screen(void);
'''
# Native headers declare these fixtures with external linkage.
for name in ['meshcore_load_radio_prefs','meshcore_save_radio_prefs','mt_region_current',
             'mt_preset_current','mt_region_info','mt_preset_info','mt_region_count',
             'mt_preset_count','mt_region_save','mt_preset_save']:
    import re
    code=re.sub(r'static (?=[^;{}\n]+\b'+name+r'\()', '', code)
source=(UI/'screens/lora/lora_chat_ui.c').read_text()
def function(signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
code+=source[source.index('enum { CFG_REGION'):source.index('enum { CFG_REGION')+source[source.index('enum { CFG_REGION'):].index(';')+1]+'\n'
a=source.index('static int s_cfg_region');b=source.index('static void radio_save_feedback',a)
code+=source[a:b]
for sig in ('static void radio_save_feedback(', 'static bool mc_range_selected(',
            'static void build_configs_view(', 'static void cycle_config(',
            'static bool is_alert_setting(', 'static void toggle_alerts(',
            'lora_proto_t ui_lora_chat_reading_protocol(', 'void ui_lora_chat_refresh_unread('):
    code+=function(sig)
manager=(UI/'ui_manager.c').read_text()
start=manager.index('static void update_lora_navigation_radio(')
end=manager.index('\n}\n',start)+3
code+=r'''
typedef int screen_id_t;
static unsigned stopped,started;
static bool is_lora_screen(int id) { return id==81; }
static void sx1262_stop_rx(void) {++stopped;}
static int sx1262_receive_continuous(void) {++started;return 0;}
'''
code+=manager[start:end]+'\n'
code+=r'''
static void build_screen(void) {
 if(s_screen)lv_obj_delete(s_screen);
 s_screen=lv_obj_create(NULL);lv_obj_set_style_bg_color(s_screen,current_theme.screen_base,0);
 build_configs_view();lv_screen_load(s_screen);lv_obj_update_layout(s_screen);
}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *b) {(void)a;(void)b;lv_display_flush_ready(d);}
static void layout(void) {
 for(unsigned i=0;i<s_menu.item_count;++i) {
  menu_component_select(&s_menu,i);lv_obj_scroll_to_view(s_menu.items[i],LV_ANIM_OFF);
  lv_obj_update_layout(s_screen);lv_area_t area;lv_obj_get_coords(s_menu.items[i],&area);
  assert(area.x1>=0 && area.x2<ui_screen_w() && area.y1>=46 && area.y2<ui_screen_h()-32);
 }
}
int main(void) {
 for(active=1;active<=2;++active) {
  update_lora_navigation_radio(81,1);update_lora_navigation_radio(1,81);
  assert(stopped==0 && started==0);
 }
 active=0;update_lora_navigation_radio(81,1);update_lora_navigation_radio(1,81);
 assert(stopped==1 && started==1);
 update_lora_navigation_radio(1,2);assert(stopped==1 && started==1);
 lv_init();lv_display_t *display=lv_display_create(240,320);
 _Alignas(LV_DRAW_BUF_ALIGN) static uint8_t buffer[320*20*2];
 lv_display_set_buffers(display,buffer,NULL,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
 lv_display_set_flush_cb(display,flush);
 for(unsigned wide=0;wide<2;++wide)for(unsigned light=0;light<2;++light) {
  lv_display_set_resolution(display,wide?320:240,wide?240:320);
  current_theme.screen_base=lv_color_hex(light?0xffffff:0);
  current_theme.bg_primary=current_theme.bg_secondary=current_theme.screen_base;
  current_theme.text_main=lv_color_hex(light?0x100025:0xffffff);
  current_theme.border_accent=lv_color_hex(0xb78aff);
  stored=(meshcore_radio_prefs_t){.freq_hz=869525000,.sf=7,.bw_hz=62500,.cr=6,.tx_power_dbm=20};
  active=1;save_error=0;build_screen();assert(s_menu.item_count==3);layout();
  assert(strstr(lv_label_get_text(s_menu.val_labels[0]),"Custom") != NULL);
  assert(is_alert_setting(2)); toggle_alerts(2); assert(alerts_enabled && menu_component_get_toggle(&s_menu,2));
  save_error=1; toggle_alerts(2); assert(alerts_enabled && menu_component_get_toggle(&s_menu,2));
  save_error=0; toggle_alerts(2); assert(!alerts_enabled); layout();
  cycle_config(0,1);assert(stored.sf==12 && stored.bw_hz==125000 && stored.cr==8);
  assert(stored.freq_hz==869525000 && stored.tx_power_dbm==20);layout();
  cycle_config(1,1);cycle_config(1,1);assert(stored.tx_power_dbm==22);
  unsigned previous=saves;cycle_config(1,1);assert(saves==previous);
  save_error=1;cycle_config(0,1);assert(stored.sf==12 && s_mc_prefs.sf==12);
  save_error=0;cycle_config(0,-1);assert(stored.sf==MESHCORE_SF && stored.freq_hz==869525000);
  active=2;build_screen();assert(s_menu.item_count==5);layout();
  assert(is_alert_setting(CFG_ALERTS)); toggle_alerts(CFG_ALERTS);assert(alerts_enabled);toggle_alerts(CFG_ALERTS);assert(!alerts_enabled);
  mt_region_selected=0;s_cfg_region=0;save_error=1;cycle_config(CFG_REGION,1);assert(mt_region_selected==0&&s_cfg_region==0);
  save_error=0;cycle_config(CFG_REGION,1);assert(mt_region_selected==1&&s_cfg_region==1);
  mt_selected=0;s_cfg_preset=0;save_error=1;cycle_config(CFG_PRESET,1);assert(mt_selected==0 && s_cfg_preset==0);
  save_error=0;cycle_config(CFG_PRESET,1);assert(mt_selected==1 && s_cfg_preset==1);
 }
 s_view=VIEW_HOME;unread=7;s_proto=0;
 menu_component_select(&s_menu,1);ui_lora_chat_refresh_unread();
 lv_obj_update_layout(s_screen);
 lv_obj_t *item=s_menu.items[0];bool found=false;
 for(unsigned i=0;i<lv_obj_get_child_count(item);++i) {
  lv_obj_t *child=lv_obj_get_child(item,i);
  if(lv_obj_check_type(child,&lv_label_class)) {assert(strstr(lv_label_get_text(child),"7 new"));found=true;break;}
 }
 assert(found && menu_component_get_selected(&s_menu)==1);
 assert(ui_lora_chat_reading_protocol()==LORA_PROTO_NONE);
 s_view=VIEW_CHAT;s_chat_follow=true;assert(ui_lora_chat_reading_protocol()==LORA_PROTO_MESHCORE);
 keyboard_open=true;assert(ui_lora_chat_reading_protocol()==LORA_PROTO_NONE);
 keyboard_open=false;s_chat_follow=false;assert(ui_lora_chat_reading_protocol()==LORA_PROTO_NONE);
 s_chat_follow=true;lv_screen_load(lv_obj_create(NULL));assert(ui_lora_chat_reading_protocol()==LORA_PROTO_NONE);
 lv_obj_delete(s_screen);s_screen=NULL;s_view=VIEW_HOME;ui_lora_chat_refresh_unread();
 puts("PASS actual LoRa config menus: range preset, retained frequency, power cap, save failure and both orientations/themes");
}
'''
test=WORK/'test.c';test.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all',
 '-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(WORK),'-I'+str(BASE)]
for folder in ('components/menu_component','components/toggle','components/intensity_bar','components/button','components/file_icon'):
    command+=['-I'+str(UI/folder/'include')]
for folder in ('meshcore','meshtastic'):
    command+=['-I'+str(LORA/folder/'include')]
command+=['-I'+str(UI/'include'), '-I'+str(ROOT/'firmware_p4/components/Drivers/sx1262/include'),
 '-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(test),
 str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
