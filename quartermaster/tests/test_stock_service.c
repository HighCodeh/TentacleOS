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

#include "qm_test_hal.h"
#include "quartermaster_service.h"
#include "qm_storage.h"
#include "spi_session.h"
#include "wardrive.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quartermaster_node.h"
static qm_node_view_t node_view={.version=1,.owner=2};
void quartermaster_node_snapshot(qm_node_view_t *out){*out=node_view;}
esp_err_t quartermaster_node_control(quartermaster_owner_t owner,unsigned action,unsigned value){
 (void)owner;(void)action;return value==QM_NODE_BISCUIT?ESP_ERR_NOT_SUPPORTED:ESP_OK;
}
void quartermaster_node_cancel(quartermaster_owner_t owner){(void)owner;}
void quartermaster_node_keepalive(void){}
static void (*pending_worker)(void *);
static void (*ble_callback)(const uint8_t *,uint8_t);
static wardrive_capture_config_t capture_config;
static wardrive_status_t capture_status;
static unsigned allocation,fail_allocation,steps,records,alerts,finished,ble_starts,ble_stops,sounds,stop_failures;
static bool task_failure,sd_busy,sd_held,ble_busy,capture_busy,capture_init_fail,flush_failure,queue_failure;
static uint32_t clock_ms,callback_id;
static int mode;
static unsigned radio_records;
static bool radio_failure;

void *heap_caps_calloc(size_t count,size_t size,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return ++allocation==fail_allocation?NULL:calloc(count,size);}
void *heap_caps_malloc(size_t size,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return ++allocation==fail_allocation?NULL:malloc(size);}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int prio,void *handle,int core,unsigned caps){
 (void)name;(void)arg;(void)handle;assert(stack>=4096&&prio==SYS_PRIO_BACKGROUND&&core==SYS_CORE_RADIO&&(caps&MALLOC_CAP_SPIRAM));
 if(task_failure)return 0;pending_worker=fn;return pdPASS;
}
void vTaskDeleteWithCaps(void *task){assert(task==NULL);}
QueueHandle_t xQueueCreateStatic(size_t capacity,size_t width,uint8_t *bytes,StaticQueue_t *control){
 if(queue_failure)return NULL;*control=(StaticQueue_t){.bytes=bytes,.width=width,.capacity=capacity,.alive=true};return control;
}
int xQueueSend(QueueHandle_t queue,const void *data,uint32_t timeout){
 (void)timeout;assert(queue&&queue->alive);if(queue->count==queue->capacity)return 0;
 memcpy(queue->bytes+((queue->head+queue->count)%queue->capacity)*queue->width,data,queue->width);queue->count++;return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void *data,uint32_t timeout){
 (void)timeout;assert(queue&&queue->alive);if(!queue->count)return 0;
 memcpy(data,queue->bytes+queue->head*queue->width,queue->width);queue->head=(queue->head+1)%queue->capacity;queue->count--;return pdTRUE;
}
void vQueueDelete(QueueHandle_t queue){assert(!capture_status.running);queue->alive=false;}
int64_t esp_timer_get_time(void){return (int64_t)clock_ms*1000;}
uint32_t esp_random(void){return 123;}
const char *esp_err_to_name(esp_err_t error){return error==ESP_OK?"OK":"mock error";}
void led_signal_info(void){}void led_signal_warning(void){}void led_signal_error(void){}
esp_err_t audio_i2s_play_song(const audio_note_t *notes,int count,float amplitude){assert(notes&&count>0&&amplitude>0);sounds++;return ESP_OK;}
bool vfs_sdcard_try_acquire(void){if(sd_busy)return false;assert(!sd_held);sd_held=true;return true;}
void vfs_sdcard_release(void){assert(sd_held);sd_held=false;}
bool vfs_sdcard_is_mounted(void){return true;}
int usb_msc_get_state(void){return USB_MSC_IDLE;}
bool resource_available(int resource,int lane,int owner){(void)lane;(void)owner;return resource!=RES_BLE||!ble_busy;}
uint32_t spi_session_start(spi_id_t op,const uint8_t *params,uint8_t length,void (*callback)(const uint8_t *,uint8_t),void (*lost)(uint32_t,spi_id_t)){
 (void)params;(void)lost;assert(op==SPI_ID_BT_APP_SNIFFER&&!length&&capture_status.capture_ready&&!ble_busy);
 ble_starts++;ble_callback=callback;callback_id=99;return 99;
}
uint32_t spi_session_callback_id(void){return callback_id;}
bool spi_session_is_active(uint32_t id){return id==99&&ble_callback!=NULL;}
esp_err_t spi_session_stop(uint32_t id){assert(id==99&&sd_held);ble_stops++;if(stop_failures){stop_failures--;return ESP_FAIL;}ble_callback=NULL;return ESP_OK;}
esp_err_t wardrive_capture_start(const wardrive_capture_config_t *config){
 assert(sd_held);if(capture_busy)return ESP_ERR_INVALID_STATE;capture_config=*config;
 capture_status=(wardrive_status_t){.running=!capture_init_fail,.capture_ready=!capture_init_fail,.radio_error=capture_init_fail?ESP_FAIL:ESP_OK};return ESP_OK;
}
void wardrive_get_status(wardrive_status_t *out){*out=capture_status;}
void wardrive_pause(bool paused){capture_status.paused=paused;}
bool wardrive_is_running(void){return capture_status.running;}
void wardrive_stop(void){capture_status.running=false;}
unsigned qm_storage_recover(const char *path){assert(sd_held&&strstr(path,"quartermaster"));return 0;}
bool qm_storage_config(const char *path,qm_config_t *config){(void)path;strcpy(config->patterns[0],"TEST");return true;}
bool qm_storage_open(qm_storage_t *storage,const char *root,uint32_t id){(void)storage;(void)root;(void)id;assert(sd_held);return true;}
bool qm_storage_observation(const qm_observation_t *observation,const wardrive_fix_t *fix,void *context){
 (void)context;assert(sd_held);records++;
 if(observation->source==QM_WIFI){assert(fix&&fix->valid&&fix->latitude==40.0);}
 else {assert(observation->mac[0]==2&&observation->mac[5]==1);}
 return true;
}
bool qm_storage_alert(const qm_alert_t *alert,void *context){(void)context;assert(alert->match.category==QM_CUSTOM_CATEGORY);alerts++;return true;}
bool qm_storage_flush(qm_storage_t *storage){(void)storage;return !flush_failure;}
bool qm_storage_finish(qm_storage_t *storage,const qm_snapshot_t *view){(void)storage;assert(sd_held&&!capture_status.running&&!view->running);finished++;return !flush_failure;}

static void sample(void){
 wardrive_capture_ap_t ap={.channel=6,.auth=3,.rssi=-42,.received_ms=clock_ms};
 ap.bssid[0]=2;ap.bssid[5]=2;strcpy(ap.ssid,"TEST");
 ap.fix=(wardrive_fix_t){.valid=true,.received_ms=clock_ms,.latitude=40.0,.longitude=-74.0};
 capture_config.on_ap(&ap);
 if(ble_callback){
  spi_ble_sniffer_frame_t frame={.addr={1,0,0,0,0,2},.rssi=-50,.len=6,.data={5,9,'T','E','S','T'}};
  ble_callback((const uint8_t *)&frame,sizeof(frame));
 }
}
static void nmea(const char *body){
 uint8_t checksum=0;for(const char *p=body;*p;p++)checksum^=(uint8_t)*p;
 char sentence[128];int count=snprintf(sentence,sizeof(sentence),"$%s*%02X\r\n",body,checksum);
 assert(count>0&&(size_t)count<sizeof(sentence));capture_config.on_nmea((const uint8_t *)sentence,(size_t)count,clock_ms);
}
void vTaskDelay(uint32_t delay){
 clock_ms+=delay;assert(++steps<300);
 if(mode==1){
  if(steps==1){assert(capture_config.keep_connection);assert(quartermaster_storage_acquire());quartermaster_storage_release();assert(sd_held);sample();}
  if(steps==2){assert(quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_PAUSE)==ESP_OK);sample();}
  if(steps==3){assert(quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_PAUSE)==ESP_OK);}
  if(steps==4){sample();assert(quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_QUIET)==ESP_OK);}
  if(steps==5)quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP);
 }else if(mode==7){
  quartermaster_owner_t owner=QUARTERMASTER_OWNER_CONSOLE;
  if(steps==1){
   assert(quartermaster_service_owner()==owner);sample();
   assert(quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP)==ESP_ERR_INVALID_STATE);
   assert(quartermaster_service_control(QUARTERMASTER_OWNER_COMPANION,QUARTERMASTER_QUIET_OFF)==ESP_ERR_INVALID_STATE);
   quartermaster_service_disconnect();clock_ms+=31000;
  }
  if(steps==2){assert(quartermaster_service_active());sample();assert(quartermaster_service_control(owner,QUARTERMASTER_PAUSE_ON)==ESP_OK);assert(quartermaster_service_control(owner,QUARTERMASTER_PAUSE_ON)==ESP_OK);}
  if(steps==3){assert(capture_status.paused);assert(quartermaster_service_control(owner,QUARTERMASTER_PAUSE_OFF)==ESP_OK);assert(quartermaster_service_control(owner,QUARTERMASTER_PAUSE_OFF)==ESP_OK);}
  if(steps==4){assert(!capture_status.paused);sample();assert(quartermaster_service_control(owner,QUARTERMASTER_QUIET_ON)==ESP_OK);assert(quartermaster_service_control(owner,QUARTERMASTER_QUIET_ON)==ESP_OK);qm_snapshot_t q;quartermaster_service_snapshot(&q);assert(q.quiet);assert(quartermaster_service_control(owner,QUARTERMASTER_QUIET_OFF)==ESP_OK);quartermaster_service_snapshot(&q);assert(!q.quiet);}
  if(steps==5)assert(quartermaster_service_control(owner,QUARTERMASTER_STOP)==ESP_OK);
 }else if(mode==2){
  assert(quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP)==ESP_ERR_INVALID_STATE);
  quartermaster_service_disconnect();
 }else if(mode==3){
  if(steps==1){callback_id=77;sample();callback_id=99;}
  if(steps==2)quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP);
 }else if(mode==4){clock_ms+=31000;}
 else if(mode==5){
  if(steps==1){
   nmea("GNGGA,120000.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,");
   nmea("GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A");
  }else{qm_snapshot_t current;quartermaster_service_snapshot(&current);assert(current.has_fix&&current.gps_online);quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP);}
 }else if(mode==6){
  if(steps==1){nmea("GNGGA,120000.00,4000.0000,N,07400.0000,W,1,09,0.8,12.0,M,0.0,M,,");nmea("GNRMC,120000.00,A,4000.0000,N,07400.0000,W,8.0,0.0,181226,,,A");}
  if(steps==2){qm_radio_event_t event={.kind=1,.received_ms=clock_ms,.lora={.length=1,.bytes={42},.rssi=-60}};assert(quartermaster_service_radio_event(&event));sample();}
  if(steps==3){quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_PAUSE);qm_radio_event_t event={.kind=1,.received_ms=clock_ms};assert(quartermaster_service_radio_event(&event));}
  if(steps==4)quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP);
 }
 else quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_STOP);
}
static void reset(void){
 assert(!quartermaster_service_active()&&!sd_held);
 allocation=fail_allocation=steps=records=alerts=finished=ble_starts=ble_stops=sounds=stop_failures=0;
 task_failure=sd_busy=ble_busy=capture_busy=capture_init_fail=flush_failure=queue_failure=false;
 radio_records=0;radio_failure=false;pending_worker=NULL;ble_callback=NULL;mode=0;clock_ms+=700000;
}
static qm_snapshot_t run(quartermaster_owner_t owner){
 assert(quartermaster_service_start(owner)==ESP_OK);assert(pending_worker);pending_worker(NULL);
 assert(!quartermaster_service_active()&&!sd_held);qm_snapshot_t view;quartermaster_service_snapshot(&view);assert(!view.finishing&&!view.running);return view;
}
int main(void){
 reset();assert(quartermaster_storage_acquire()&&sd_held);assert(quartermaster_storage_acquire());
 quartermaster_storage_release();assert(sd_held);quartermaster_storage_release();assert(!sd_held);
 reset();mode=1;qm_snapshot_t view=run(QUARTERMASTER_OWNER_NATIVE);
 assert(records==2&&alerts==2&&view.wifi_unique==1&&view.ble_unique==1&&finished==1&&ble_starts==1&&ble_stops==1);
 reset();mode=3;view=run(QUARTERMASTER_OWNER_NATIVE);assert(records==1&&view.ble_unique==0);
 reset();mode=5;view=run(QUARTERMASTER_OWNER_NATIVE);assert(!view.has_fix&&!view.gps_online);
 reset();stop_failures=2;run(QUARTERMASTER_OWNER_NATIVE);assert(ble_stops==3&&finished==1);
 reset();ble_busy=true;mode=1;view=run(QUARTERMASTER_OWNER_NATIVE);assert(records==1&&!ble_starts&&!ble_stops&&!view.ble_ok);
 reset();sd_busy=true;run(QUARTERMASTER_OWNER_NATIVE);assert(!finished&&!ble_starts);
 reset();capture_busy=true;run(QUARTERMASTER_OWNER_NATIVE);assert(finished==1&&!ble_starts);
 reset();capture_init_fail=true;run(QUARTERMASTER_OWNER_NATIVE);assert(!ble_starts);
 reset();fail_allocation=1;run(QUARTERMASTER_OWNER_NATIVE);assert(!finished);
 reset();fail_allocation=2;run(QUARTERMASTER_OWNER_NATIVE);assert(!finished);
 reset();queue_failure=true;run(QUARTERMASTER_OWNER_NATIVE);assert(finished==1&&!ble_starts);
 reset();task_failure=true;assert(quartermaster_service_start(QUARTERMASTER_OWNER_NATIVE)==ESP_ERR_NO_MEM);assert(!quartermaster_service_active());
 reset();mode=2;run(QUARTERMASTER_OWNER_COMPANION);assert(finished==1&&ble_stops==1);
 reset();mode=4;run(QUARTERMASTER_OWNER_COMPANION);assert(finished==1&&ble_stops==1);
 reset();flush_failure=true;view=run(QUARTERMASTER_OWNER_NATIVE);assert(view.storage_errors>0&&!view.storage_ok);
 reset();mode=6;view=run(QUARTERMASTER_OWNER_NATIVE);assert(radio_records==1&&records==2&&alerts==2);
 reset();mode=6;radio_failure=true;view=run(QUARTERMASTER_OWNER_NATIVE);assert(radio_records==1&&view.storage_errors>0&&!view.storage_ok);
 // The pre-timeout and paused samples are discarded; fresh post-resume Wi-Fi/BLE still save and alert.
 reset();mode=7;view=run(QUARTERMASTER_OWNER_CONSOLE);assert(finished==1&&records>=2&&alerts>=2);
 assert(quartermaster_service_start(QUARTERMASTER_OWNER_NONE)==ESP_ERR_INVALID_ARG);
 assert(quartermaster_service_control((quartermaster_owner_t)-1,QUARTERMASTER_STOP)==ESP_ERR_INVALID_ARG);
 puts("PASS: stock service capture, GPS hints, BLE byte order/stale sessions, pause, quiet, ownership, allocation/storage failures, disconnect/lease cleanup");
 return 0;
}
bool qm_storage_radio(qm_storage_t *storage, const qm_radio_event_t *event, const wardrive_fix_t *fix) {(void)storage;assert(event->kind==1&&fix&&fix->valid&&fix->latitude==40.0&&event->lora.bytes[0]==42);radio_records++;return !radio_failure;}
