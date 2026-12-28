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

#include "qm_ui.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
static qm_core_t core;
static qm_credentials_status_t keys={0,true};
static qm_upload_view_t upload;
static unsigned upload_starts,upload_cancels;
static bool upload_action(qm_upload_action_t action,uint32_t id,unsigned site){
 if(action==QM_UPLOAD_START_ACTION){upload_starts++;upload.file_id=id;upload.site=site;upload.busy=true;upload.total=4096;upload.upload.state=QM_UPLOAD_SENDING;upload.upload.sent=2048;}
 if(action==QM_UPLOAD_CANCEL_ACTION){upload_cancels++;upload.busy=false;upload.upload.state=QM_UPLOAD_CANCELLED;}
 qm_ui_upload_status(&upload);return true;
}
static bool fail_save;
static unsigned saved,records,alerts,stops;
static bool record(const qm_observation_t *,const wardrive_fix_t *,void *){records++;return true;}
static bool alert(const qm_alert_t *,void *){alerts++;return true;}
static bool key_save(qm_credential_t field,const char *value,size_t length){
 assert(qm_credentials_valid(field,value,length));if(fail_save)return false;
 if(length)keys.present|=1U<<field;else keys.present&=~(1U<<field);saved++;
 qm_ui_credentials(&keys);return true;
}
static bool theme_save(unsigned theme){qm_ui_palette_t p={};if(theme)assert(qm_theme_palette(theme,&p));else p={0,0x111111,0xffff00,0xffffff,0xaaaaaa,0x444444,0xff8800};qm_ui_retheme(&p);return !fail_save;}
static void action(qm_action_t value){
 if(value==QM_ACTION_START)qm_core_start(&core,100);
 else if(value==QM_ACTION_STOP){stops++;qm_core_stop(&core);}
 else if(value==QM_ACTION_KEYS_REFRESH)qm_ui_credentials(&keys);
}
static bool contains(lv_obj_t *object,const char *value){
 if(lv_obj_has_flag(object,LV_OBJ_FLAG_HIDDEN))return false;
 if(lv_obj_check_type(object,&lv_label_class)&&strstr(lv_label_get_text(object),value))return true;
 for(uint32_t i=0;i<lv_obj_get_child_count(object);i++)if(contains(lv_obj_get_child(object,i),value))return true;
 return false;
}
static void bounds(lv_obj_t *object){
 if(lv_obj_has_flag(object,LV_OBJ_FLAG_HIDDEN))return;
 if(lv_obj_check_type(object,&lv_label_class)){
  lv_area_t area;lv_obj_get_coords(object,&area);assert(area.x1>=0&&area.y1>=0&&area.x2<240&&area.y2<320);
 }
 for(uint32_t i=0;i<lv_obj_get_child_count(object);i++)bounds(lv_obj_get_child(object,i));
}
static void update(uint32_t now){qm_ui_update(&core.view,now);lv_obj_update_layout(lv_screen_active());bounds(lv_screen_active());}
static void observe(unsigned sequence){
 qm_observation_t entry={};entry.source=QM_WIFI;entry.rssi=-45;entry.mac[0]=2;entry.mac[5]=(uint8_t)sequence;
 strcpy(entry.name,"FieldBeacon");entry.received_ms=1000+sequence*1000;
 assert(qm_core_observe(&core,&entry));update(entry.received_ms);
}
int main(){
 lv_init();lv_display_create(240,320);qm_config_t config;qm_config_defaults(&config);strcpy(config.patterns[0],"FieldBeacon*");
 qm_core_init(&core,&config);core.record=record;core.alert=alert;core.view.storage_ok=core.view.radio_ok=core.view.ble_ok=true;
 qm_ui_configure(nullptr,5);qm_ui_init(action,true);qm_ui_key_handler(key_save);qm_ui_credentials(&keys);
 qm_ui_key(QM_KEY_OK);assert(qm_ui_is_home());update(100);
 for(const char *name:{"Wardrive","Recon","Logs","Radio","Hardware","Settings","Stats","Node"})assert(contains(lv_screen_active(),name));
 qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_WARDRIVE);qm_ui_key(QM_KEY_OK);assert(core.view.running);
 const unsigned expected[]={QM_PAGE_RECON,QM_PAGE_LOGS,QM_PAGE_RADIO,QM_PAGE_HARDWARE,QM_PAGE_SETTINGS,QM_PAGE_STATS,QM_PAGE_NODE,QM_PAGE_WARDRIVE};
 for(unsigned i=0;i<8;i++){
  qm_ui_key(QM_KEY_BACK);assert(qm_ui_is_home());qm_ui_key(QM_KEY_RIGHT);qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==expected[i]);
  observe(i);assert(core.view.running&&records==i+1&&stops==0);
  if(i==0)assert(alerts>0&&contains(lv_screen_active(),"Alert:"));
 }
 qm_ui_open_page(QM_PAGE_SETTINGS);qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_KEYS);
 qm_ui_key(QM_KEY_OK);assert(qm_ui_is_editing());assert(qm_ui_keyboard_text("fixture-secret+/_="));update(9500);
 assert(!contains(lv_screen_active(),"fixture-secret"));assert(contains(lv_screen_active(),"********"));
 observe(9);assert(core.view.running&&stops==0);
 fail_save=true;qm_ui_keyboard_save();assert(qm_ui_is_editing()&&!saved);update(10500);assert(contains(lv_screen_active(),"Save failed"));
 fail_save=false;qm_ui_keyboard_save();assert(!qm_ui_is_editing()&&saved==1&&keys.present==1);
 qm_ui_key(QM_KEY_OK);assert(qm_ui_keyboard_text("discarded-value"));qm_ui_key(QM_KEY_BACK);assert(saved==1);
 qm_ui_key(QM_KEY_LEFT);qm_ui_key(QM_KEY_BACK);assert(keys.present==1);
 qm_ui_key(QM_KEY_LEFT);qm_ui_key(QM_KEY_OK);assert(keys.present==0&&saved==2);
 qm_ui_key(QM_KEY_OK);char limit[257];memset(limit,'x',256);limit[256]=0;assert(qm_ui_keyboard_text(limit));
 assert(!qm_ui_keyboard_text("y"));qm_ui_keyboard_backspace();assert(qm_ui_keyboard_text("z"));
 assert(!qm_ui_keyboard_text("\n"));qm_ui_key(QM_KEY_BACK);assert(saved==2);
 qm_ui_upload_handler(upload_action);upload.count=1;upload.logs[0]={0x12345678,4096,1800000000,0};qm_ui_upload_status(&upload);
 qm_ui_open_page(QM_PAGE_LOGS);update(11500);assert(contains(lv_screen_active(),"12345678"));
 qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_UPLOAD);update(11600);
 qm_ui_key(QM_KEY_OK);assert(!upload_starts);qm_ui_key(QM_KEY_OK);assert(upload_starts==1&&upload.busy);update(11700);
 assert(contains(lv_screen_active(),"50%"));observe(11);assert(core.view.running&&stops==0);
 qm_ui_key(QM_KEY_BACK);assert(qm_ui_page()==QM_PAGE_LOGS&&upload.busy&&!upload_cancels);qm_ui_key(QM_KEY_OK);
 qm_ui_key(QM_KEY_OK);assert(upload_cancels==1&&!upload.busy);update(11800);
 upload.upload.state=QM_UPLOAD_FAILED;upload.upload.error=QM_UPLOAD_REPLY;qm_ui_upload_status(&upload);update(11900);
 assert(contains(lv_screen_active(),"Unrecognized service reply"));
 upload.busy=true;upload.site=QM_SITE_WARDRIFT;upload.upload.state=QM_UPLOAD_SENDING;upload.upload.error=0;
 qm_ui_upload_status(&upload);update(11910);assert(contains(lv_screen_active(),"Wardrift"));
 qm_ui_key(QM_KEY_BACK);assert(qm_ui_page()==QM_PAGE_LOGS);qm_ui_key(QM_KEY_OK);update(11920);
 upload.busy=false;upload.upload.state=QM_UPLOAD_FAILED;upload.upload.error=QM_UPLOAD_AUTH;
 qm_ui_upload_status(&upload);update(11930);
 assert(contains(lv_screen_active(),"Wardrift")&&contains(lv_screen_active(),"API key not accepted"));
 qm_ui_open_page(QM_PAGE_RADIO);update(12000);assert(contains(lv_screen_active(),"LoRa / SX1262"));
 qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_LORA);update(12000);
 core.view.lora.state=QM_RECEIVER_ERROR;strcpy(core.view.lora.message,"LoRa busy in another app");update(12000);assert(contains(lv_screen_active(),"LoRa busy"));
 qm_ui_key(QM_KEY_BACK);assert(qm_ui_page()==QM_PAGE_RADIO);qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_SDR);
 core.view.sdr.state=QM_RECEIVER_ERROR;strcpy(core.view.sdr.message,"R820T2 identification / 0x106");update(12000);assert(contains(lv_screen_active(),"R820T2 identification"));
 core.view.sdr.state=QM_RECEIVER_LISTENING;core.view.sdr.sample_rate=1024000;core.view.sdr.frequency_hz=100100000;memset(core.view.sdr.spectrum,75,sizeof(core.view.sdr.spectrum));update(12000);
 core.view.sdr.mode=1;core.view.sdr.aircraft_count=3;core.view.sdr.aircraft[0].icao=1;core.view.sdr.aircraft[1].icao=2;core.view.sdr.aircraft[2].icao=3;update(12000);qm_ui_key(QM_KEY_DOWN);update(12000);assert(contains(lv_screen_active(),"000002"));
 core.view.sdr.aircraft[1].has_position=true;core.view.sdr.aircraft[1].latitude=-89.99999;core.view.sdr.aircraft[1].longitude=-179.99999;
 update(12000);assert(contains(lv_screen_active(),"-179.99999"));
 qm_ui_key(QM_KEY_UP);assert(qm_ui_page()==QM_PAGE_SDR_SETTINGS);update(12000);
 assert(contains(lv_screen_active(),"Stop SDR to edit"));observe(12);assert(core.view.running&&stops==0);
 qm_ui_key(QM_KEY_BACK);assert(qm_ui_page()==QM_PAGE_SDR);
 qm_ui_key(QM_KEY_BACK);assert(core.view.running&&stops==0);qm_ui_key(QM_KEY_BACK);assert(qm_ui_is_home());
 qm_ui_theme_handler(theme_save);qm_ui_open_page(QM_PAGE_SETTINGS);update(12010);
 for(unsigned i=0;i<4;i++)qm_ui_key(QM_KEY_DOWN);
 update(12020);assert(contains(lv_screen_active(),"Theme"));qm_ui_key(QM_KEY_OK);assert(qm_ui_page()==QM_PAGE_THEMES);
 for(unsigned theme=0;theme<QM_THEME_COUNT;theme++){
   qm_ui_key(QM_KEY_OK);update(12030+theme);assert(contains(lv_screen_active(),"Selected"));
   observe(20+theme);assert(core.view.running&&stops==0);qm_ui_key(QM_KEY_DOWN);
 }
 fail_save=true;qm_ui_key(QM_KEY_OK);update(12050);assert(contains(lv_screen_active(),"Could not save"));fail_save=false;
 qm_ui_open_page(QM_PAGE_NODE);update(12060);assert(contains(lv_screen_active(),"JCMK Wardriver")&&contains(lv_screen_active(),"Biscuit node"));
 qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);update(12070);assert(contains(lv_screen_active(),"Pair with your own manager"));
 qm_ui_key(QM_KEY_BACK);qm_ui_key(QM_KEY_UP);qm_ui_key(QM_KEY_OK);
 qm_node_view_t node={};node.state=QM_NODE_CHOOSE;node.count=4;
 for(unsigned i=0;i<4;i++){node.candidates[i][0]=2;node.candidates[i][5]=i;}
 qm_ui_node_status(&node);update(12080);assert(contains(lv_screen_active(),"02:00:00:00:00:03"));
 qm_ui_key(QM_KEY_BACK);qm_ui_key(QM_KEY_DOWN);qm_ui_key(QM_KEY_OK);
 node.kind=QM_NODE_BISCUIT;node.state=QM_NODE_SCANNING;node.active=1;node.sent=12;
 strcpy(node.message,"Passive scan / manager supplies GPS");qm_ui_node_status(&node);
 for(unsigned theme=1;theme<QM_THEME_COUNT;theme++){assert(theme_save(theme));update(12100+theme);assert(contains(lv_screen_active(),"Storage: check Biscuit log")&&!contains(lv_screen_active(),"Saved by core"));}
 assert(core.view.running&&stops==0);
 qm_ui_open_page(QM_PAGE_HOME);qm_ui_request_stop();update(12000);assert(qm_ui_confirming());
 qm_ui_key(QM_KEY_BACK);assert(core.view.running&&stops==0);qm_ui_request_stop();qm_ui_key(QM_KEY_OK);assert(!core.view.running&&stops==1);
 qm_ui_deinit();puts("PASS: eight native home destinations, live recording/alerts across navigation, label bounds, key redaction/save failure/cancel/removal/limits, explicit stop");
}
