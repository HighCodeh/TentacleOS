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


"""Connections USB polling ownership with real LVGL and a mocked USB mux."""
from pathlib import Path
import subprocess,sys
ROOT=Path(__file__).resolve().parents[3]
fixture=Path(__file__).with_name('test_subghz_presets_ui.py').read_text()
exec(fixture[:fixture.index('for path in (UI /')].replace('subghz-presets','connections-lifecycle'))
for name in ('host_link.h','lv_port_indev.h','power_manager.h','tusb_desc.h'):
 write(name,'')
write('esp_log.h','#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n')
code=code.replace('static void notify(int type, const char *message) { (void)type; (void)message; assert(false); }','static void notify(int type,const char *message){(void)type;(void)message;++notices;}')
code=code.replace('static void ui_switch_screen(int screen) { assert(screen == SCREEN_SUBGHZ_MENU); ++backs; }','static void ui_switch_screen(int screen){(void)screen;++backs;}')
for path in (UI/'components/button/control_glyphs.c',UI/'components/button/control_skin_ui.c',
 UI/'components/scroll/ui_scroll.c',UI/'components/file_icon/file_icon_ui.c',UI/'components/list/ui_list.c',
 UI/'components/toggle/toggle_ui.c',UI/'components/intensity_bar/intensity_bar_ui.c',UI/'components/menu_component/menu_component_ui.c'):
 code+=f'\n#define TAG fixture_{path.stem}_tag\n#include "{path}"\n#undef TAG\n'
code+=r'''
#define NOTIFY_INFO 0
#define ESP_ERR_NOT_FINISHED 0x107
#define SCREEN_SETTINGS 20
#define SCREEN_WIFI_SETTINGS 21
#define SCREEN_BLUETOOTH_SETTINGS 22
static bool native,fail_timer,fail_root;
static int result,leases;
static unsigned cdc,requests;
static bool usb_mux_is_native(void){return native;}
static int usb_mux_result(void){return result;}
static int usb_mux_request_native(bool n){(void)n;++requests;return 0;}
static int host_link_cdc_init(void){++cdc;return 0;}
static void power_manager_no_sleep_acquire(void){++leases;}
static void power_manager_no_sleep_release(void){--leases;assert(leases>=0);}
static lv_obj_t *ui_chrome_screen_create(void){return fail_root?NULL:lv_obj_create(NULL);}
static lv_timer_t *checked_timer(lv_timer_cb_t cb,uint32_t ms,void *u){return fail_timer?NULL:lv_timer_create(cb,ms,u);}
#define lv_timer_create checked_timer
'''
code+=f'#include "{UI}/screens/connection_settings/connection_settings_ui.c"\n'
code+=r'''
#undef lv_timer_create
static void tick(void){assert(s_usb_timer);usb_status_cb(s_usb_timer);}
int main(void){
 lv_init();lv_display_t *d=lv_display_create(240,320);
 for(unsigned wide=0;wide<2;++wide){
  lv_display_set_resolution(d,wide?320:240,wide?240:320);gradient_count=0;
  ui_connection_settings_open();assert(s_is_open&&s_usb_timer&&s_menu.item_count==3);
  ui_connection_settings_close();assert(!s_is_open&&!s_usb_timer&&!leases);
  ui_connection_settings_open();conn_toggle(IDX_USB_NATIVE);assert(s_usb_pending&&requests);
  result=ESP_ERR_NOT_FINISHED;ui_connection_settings_close();assert(s_usb_timer);tick();assert(s_usb_pending);
  native=true;result=0;unsigned before=cdc;tick();assert(!s_usb_pending&&cdc==before+1&&leases==1&&s_usb_timer);
  ui_connection_settings_close();assert(leases==1&&s_usb_timer);
  native=false;tick();assert(!leases&&!s_usb_timer);
  ui_connection_settings_open();assert(s_is_open);lv_obj_t *old=s_screen_conn;
  lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);assert(!s_screen_conn&&!s_is_open&&!s_usb_timer);
  fail_timer=true;ui_connection_settings_open();assert(!s_is_open&&!s_screen_conn&&!s_usb_timer);fail_timer=false;
  fail_root=true;ui_connection_settings_open();assert(!s_is_open&&!s_screen_conn);fail_root=false;
  ui_connection_settings_open();old=s_screen_conn;
  native=true;tick();assert(leases==1);
  lv_screen_load(lv_obj_create(NULL));lv_obj_delete(old);assert(!s_is_open&&s_usb_timer&&leases==1);
  native=false;tick();assert(!s_usb_timer&&!leases);
 }
 puts("PASS: Connections close/delete stops idle polling, pending mux completes off-screen, native lease balanced, repeated entry and allocation failures");
}
'''
test=WORK/'test.c';test.write_text(NOTICE+code)
command=['cc','-std=gnu11','-g','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-DLV_CONF_INCLUDE_SIMPLE','-DLV_KCONFIG_IGNORE','-I'+str(WORK),'-I'+str(BASE)]
for folder in ('components/menu_component','components/toggle','components/intensity_bar','components/button','components/file_icon','screens/connection_settings'):
 command+=['-I'+str(UI/folder/'include')]
command+=['-I'+str(UI/'include'),'-I'+str(ROOT/'firmware_p4/managed_components/lvgl__lvgl'),str(test),str(BASE/'build/lvgl-build/lib/liblvgl.a'),'-lm','-o',str(WORK/'test')]
subprocess.run(command,check=True,timeout=60)
subprocess.run([str(WORK/'test')],check=True,timeout=30)
