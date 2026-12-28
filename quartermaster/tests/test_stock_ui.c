// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include "qm_test_ui_hal.h"
#include "quartermaster_service.h"
#include "quartermaster_upload.h"
#include "qm_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../firmware_p4/components/Applications/ui/screens/quartermaster/quartermaster_ui.c"

ui_theme_t current_theme;
#include "quartermaster_node.h"
static qm_node_view_t node_view={.version=1,.owner=2};
void quartermaster_node_snapshot(qm_node_view_t *out){*out=node_view;}
esp_err_t quartermaster_node_control(quartermaster_owner_t owner,unsigned action,unsigned value){
 (void)owner;(void)action;return value==QM_NODE_BISCUIT?ESP_ERR_NOT_SUPPORTED:ESP_OK;
}
void quartermaster_node_cancel(quartermaster_owner_t owner){(void)owner;}
void quartermaster_node_keepalive(void){}
static bool landscape,screen_failure,active;
static unsigned rotations,stops;
static screen_id_t navigation;
static quartermaster_owner_t owner;
static qm_snapshot_t snapshot;
static qm_credentials_status_t keys = {.available = true};
static unsigned theme_id;
unsigned quartermaster_preferences_theme(void) { return theme_id; }
esp_err_t quartermaster_preferences_set_theme(unsigned theme) {
 if (theme >= QM_THEME_COUNT) return ESP_ERR_INVALID_ARG; theme_id=theme; return ESP_OK;
}
esp_err_t quartermaster_preferences_status(qm_credentials_status_t *out) { *out = keys; return ESP_OK; }
esp_err_t quartermaster_preferences_set(qm_credential_t field, const char *value, size_t length) {
 if (!qm_credentials_valid(field, value, length)) return ESP_ERR_INVALID_ARG;
 if (length) keys.present |= (1U << field); else keys.present &= ~(1U << field);
 return ESP_OK;
}
static void (*handler)(const input_event_t *,void *);
static lv_display_t *display;
bool lvgl_glue_is_landscape(void){return landscape;}
void lvgl_glue_toggle_rotation(void){landscape=!landscape;rotations++;lv_display_set_resolution(display,landscape?320:240,landscape?240:320);}
lv_obj_t *ui_chrome_screen_create(void){return screen_failure?NULL:lv_obj_create(NULL);}
void ui_screen_load_owned(lv_obj_t **slot,lv_obj_t *screen){*slot=screen;lv_screen_load(screen);}
void ui_input_set_screen_handler(void (*fn)(const input_event_t *,void *),void *context){(void)context;handler=fn;}
void ui_switch_screen(screen_id_t screen){navigation=screen;quartermaster_ui_stop();}
int ui_screen_w(void){return landscape?320:240;}int ui_screen_h(void){return landscape?240:320;}
lv_color_t ui_theme_get_accent(void){return current_theme.accent;}
void notify(int level,const char *message){(void)level;(void)message;}
void led_signal_warning(void){}void led_signal_error(void){}
int64_t esp_timer_get_time(void){return (int64_t)lv_tick_get()*1000;}
const char *esp_err_to_name(esp_err_t error){return error==ESP_OK?"OK":"Busy";}
esp_err_t quartermaster_service_start(quartermaster_owner_t requested){owner=requested;active=true;snapshot.running=true;return ESP_OK;}
esp_err_t quartermaster_service_control(quartermaster_owner_t requested,quartermaster_control_t control){
 if(active&&requested!=owner)return ESP_ERR_INVALID_STATE;
 if(control==QUARTERMASTER_STOP){stops++;if(active)snapshot.finishing=true;}
 return ESP_OK;
}
void quartermaster_service_snapshot(qm_snapshot_t *out){*out=snapshot;}
bool quartermaster_service_active(void){return active;}
quartermaster_owner_t quartermaster_service_owner(void){return owner;}
static void press(input_button_t button){input_event_t event={.action=INPUT_ACTION_PRESS,.button=button};assert(handler);handler(&event,NULL);refresh(NULL);}
static void destroy(void){quartermaster_ui_stop();if(s_screen!=NULL){lv_obj_t *blank=lv_obj_create(NULL);lv_screen_load(blank);lv_obj_delete(s_screen);}navigation=SCREEN_NONE;}
static qm_upload_view_t upload_view;
void quartermaster_upload_snapshot(qm_upload_view_t *out){*out=upload_view;}
void quartermaster_upload_keepalive(void){}
esp_err_t quartermaster_upload_list(quartermaster_owner_t owner,uint32_t after){upload_view.owner=owner;upload_view.cursor=after;return ESP_OK;}
esp_err_t quartermaster_upload_start(quartermaster_owner_t owner,uint32_t id,qm_site_t site){upload_view.owner=owner;upload_view.file_id=id;upload_view.site=site;return ESP_OK;}
esp_err_t quartermaster_upload_cancel(quartermaster_owner_t owner){(void)owner;upload_view.busy=false;return ESP_OK;}
int main(void){
 lv_init();display=lv_display_create(320,240);landscape=true;
 current_theme=(ui_theme_t){.screen_base=lv_color_hex(0x080808),.bg_secondary=lv_color_hex(0x191814),.text_main=lv_color_hex(0xf7edce),.text_secondary=lv_color_hex(0xb6b3a9),.border_inactive=lv_color_hex(0x4b4030),.accent=lv_color_hex(0xf5b301)};
 snapshot.storage_ok=snapshot.radio_ok=true;snapshot.gps_baud=9600;
 quartermaster_ui_open();assert(!landscape&&qm_ui_healthy()&&qm_ui_is_booting());
 press(INPUT_BTN_BACK);assert(!qm_ui_is_booting()&&navigation==SCREEN_NONE);
 for(unsigned i=0;i<8;i++)press(INPUT_BTN_RIGHT);assert(qm_ui_is_home());
 current_theme.screen_base=lv_color_hex(0xffffff);current_theme.text_main=lv_color_hex(0x101010);current_theme.accent=lv_color_hex(0x004400);refresh(NULL);assert(qm_ui_healthy());
 press(INPUT_BTN_BACK);assert(navigation==SCREEN_GAMES_MENU&&landscape&&!qm_ui_healthy());
 destroy();unsigned before=rotations;landscape=false;lv_display_set_resolution(display,240,320);
 quartermaster_ui_open();press(INPUT_BTN_OK);press(INPUT_BTN_OK);press(INPUT_BTN_OK);assert(active);refresh(NULL);
 unsigned running_stops=stops;
 press(INPUT_BTN_BACK);assert(qm_ui_is_home()&&active&&stops==running_stops);
 for(unsigned i=0;i<8;i++){press(INPUT_BTN_RIGHT);press(INPUT_BTN_OK);assert(active&&stops==running_stops);press(INPUT_BTN_BACK);assert(qm_ui_is_home());}
 press(INPUT_BTN_BACK);assert(qm_ui_confirming());press(INPUT_BTN_BACK);assert(!qm_ui_confirming()&&navigation==SCREEN_NONE);
 press(INPUT_BTN_BACK);press(INPUT_BTN_OK);assert(s_leaving&&snapshot.finishing&&navigation==SCREEN_NONE);
 active=false;snapshot.running=snapshot.finishing=false;refresh(NULL);assert(navigation==SCREEN_GAMES_MENU&&!landscape&&rotations==before);
 destroy();quartermaster_ui_open();press(INPUT_BTN_OK);press(INPUT_BTN_OK);press(INPUT_BTN_OK);refresh(NULL);press(INPUT_BTN_BACK);assert(qm_ui_is_home());
 press(INPUT_BTN_BACK);press(INPUT_BTN_OK);assert(s_leaving);
 active=false;snapshot.running=snapshot.finishing=false;snapshot.storage_errors=1;refresh(NULL);
 assert(navigation==SCREEN_NONE&&!s_leaving);press(INPUT_BTN_BACK);assert(navigation==SCREEN_GAMES_MENU);
 snapshot.storage_errors=0;
 destroy();quartermaster_ui_open();assert(qm_ui_is_booting());press(INPUT_BTN_OK);
 active=true;owner=QUARTERMASTER_OWNER_COMPANION;snapshot.running=true;
 unsigned prior_stops=stops;press(INPUT_BTN_BACK);assert(navigation==SCREEN_GAMES_MENU&&active&&stops==prior_stops);
 active=false;snapshot.running=false;destroy();
 quartermaster_ui_open();press(INPUT_BTN_OK);active=true;owner=QUARTERMASTER_OWNER_CONSOLE;snapshot.running=true;prior_stops=stops;
 press(INPUT_BTN_BACK);assert(navigation==SCREEN_GAMES_MENU&&active&&stops==prior_stops);
 active=false;snapshot.running=false;destroy();
 screen_failure=true;quartermaster_ui_open();assert(!qm_ui_healthy());press(INPUT_BTN_BACK);assert(navigation==SCREEN_GAMES_MENU);screen_failure=false;
 quartermaster_ui_stop();quartermaster_ui_stop();
 puts("PASS: native launcher entry/exit, portrait lease restoration, boot replay, home navigation without capture teardown, theme changes, save/cancel, foreign ownership, allocation failure and idempotent cleanup");
 return 0;
}
