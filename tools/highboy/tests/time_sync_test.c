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

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include PRODUCTION_SOURCE
#define TAG host_time_tag
#include HOST_TIME_SOURCE
#undef TAG

static pthread_t thread;
static pthread_mutex_t step_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t step_condition=PTHREAD_COND_INITIALIZER;
static unsigned iterations, permits;
static bool exit_worker;
static void (*task_function)(void *);
static atomic_llong now_us;
static bool fail_task, bridge_alive=true, network_connected=true, network_sample=true;
static unsigned creates, power_holds, sync_requests, sends, clock_sets;
static unsigned failed_releases;
static esp_err_t save_error, bridge_error;
static uint8_t stored[PREFS_SIZE], staging[PREFS_SIZE];
static bool has_preferences;
static unsigned malformed;
static time_t clock_epoch=1900000000;
static sys_time_state_t clock_state=SYS_TIME_STATE_ESTIMATED;
static sys_time_source_t clock_source;

const char *esp_err_to_name(esp_err_t error){(void)error;return "fixture";}
int64_t esp_timer_get_time(void){return atomic_load(&now_us);}
static void *task_entry(void *argument){task_function(argument);return NULL;}
int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,void *arg,
                           unsigned priority,TaskHandle_t *handle,unsigned core){
  assert(!strcmp(name,"clock_sync")&&stack==4096&&priority==SYS_PRIO_BACKGROUND_LO&&core==SYS_CORE_RADIO&&!arg&&!handle);
  ++creates;if(fail_task)return 0;task_function=fn;assert(!pthread_create(&thread,NULL,task_entry,NULL));return pdPASS;
}
void vTaskDelay(unsigned ticks){
  assert(ticks==1000);assert(!pthread_mutex_lock(&step_lock));++iterations;
  assert(!pthread_cond_broadcast(&step_condition));
  while(!permits&&!exit_worker)assert(!pthread_cond_wait(&step_condition,&step_lock));
  if(exit_worker){pthread_mutex_unlock(&step_lock);pthread_exit(NULL);}
  --permits;atomic_fetch_add(&now_us,1000000);assert(!pthread_mutex_unlock(&step_lock));
}
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task){assert(!task);return 1536;}
void led_signal_info(void){} void led_signal_warning(void){} void led_signal_error(void){}
esp_err_t power_manager_no_sleep_acquire(void){++power_holds;return ESP_OK;}
esp_err_t power_manager_no_sleep_release(void){assert(power_holds);if(failed_releases){--failed_releases;return ESP_FAIL;}--power_holds;return ESP_OK;}
esp_err_t nvs_open(const char *name,int mode,nvs_handle_t *out){assert(!strcmp(name,PREFS_NAMESPACE));(void)mode;*out=1;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *size){
 assert(h==1&&!strcmp(key,PREFS_KEY)&&*size>=sizeof(stored));
 if(!has_preferences)return ESP_ERR_NVS_NOT_FOUND;memcpy(out,stored,sizeof(stored));*size=sizeof(stored);return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){
 assert(h==1&&!strcmp(key,PREFS_KEY)&&size==sizeof(stored));memcpy(staging,data,size);return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h){assert(h==1);if(save_error)return save_error;memcpy(stored,staging,sizeof(stored));has_preferences=true;return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1);}
bool spi_bridge_is_alive(void){return bridge_alive;}
esp_err_t spi_bridge_send_command(spi_id_t id,const uint8_t *payload,uint8_t length,
 spi_header_t *header,uint8_t *out,size_t capacity,uint32_t timeout){
 assert(id==SPI_ID_TIME_NTP_CONFIG&&length==4&&capacity==25&&timeout==1000&&payload[0]==1);
 ++sends;if(payload[3])++sync_requests;if(bridge_error)return bridge_error;
 memset(out,0,capacity);header->length=24;out[0]=1;out[1]=payload[1];out[2]=payload[2];
 out[3]=network_connected;out[4]=payload[1]&&network_connected;out[5]=network_sample&&out[4];
 uint64_t epoch=1900000000;memcpy(out+8,&epoch,8);
 if(malformed==1)header->length=25;else if(malformed==2)out[6]=1;else if(malformed==3)out[3]=2;
 else if(malformed==4){uint64_t bad=1;memcpy(out+8,&bad,8);}
 return ESP_OK;
}
esp_err_t sys_time_set(time_t epoch,sys_time_source_t source){clock_epoch=epoch;clock_state=SYS_TIME_STATE_SYNCED;clock_source=source;++clock_sets;return ESP_OK;}
time_t sys_time_now(void){return clock_epoch+atomic_load(&now_us)/1000000;}
sys_time_state_t sys_time_state(void){return clock_state;}
sys_time_source_t sys_time_source(void){return clock_source;}
static void step(unsigned count){
 for(unsigned index=0;index<count;index++){
  assert(!pthread_mutex_lock(&step_lock));unsigned target=iterations+1;++permits;
  assert(!pthread_cond_broadcast(&step_condition));while(iterations<target)assert(!pthread_cond_wait(&step_condition,&step_lock));
  assert(!pthread_mutex_unlock(&step_lock));
 }
}
static time_sync_snapshot_t state(void){time_sync_snapshot_t value;time_sync_snapshot(&value);return value;}
int main(void){
 fail_task=true;assert(time_sync_start()==ESP_ERR_NO_MEM&&!s_is_started);fail_task=false;
 assert(time_sync_start()==ESP_OK);assert(!pthread_mutex_lock(&step_lock));while(!iterations)assert(!pthread_cond_wait(&step_condition,&step_lock));pthread_mutex_unlock(&step_lock);
 assert(state().is_ready&&!state().is_busy&&state().is_synchronized&&clock_sets==1&&!power_holds);
 assert(time_sync_start()==ESP_OK&&creates==2);
 uint32_t ticket;time_sync_preferences_t preference={.is_automatic=true,.region=1,.zone=1};
 assert(time_sync_save(&preference,&ticket)==ESP_OK);preference.zone=39;
 assert(time_sync_request(&ticket)==ESP_ERR_INVALID_STATE);step(1);
 assert(state().preferences.zone==1&&state().completed_ticket==state().ticket&&!power_holds);
 assert(strstr(state().local_time,"2030-")!=NULL);
 assert(!strcmp(getenv("TZ"),TIME_ZONES[1].rule));
 time_sync_preferences_t loaded;assert(load_preferences(&loaded)==ESP_OK&&loaded.zone==1);
 save_error=ESP_FAIL;preference.zone=16;assert(time_sync_save(&preference,&ticket)==ESP_OK);step(1);
 assert(state().error==ESP_FAIL&&state().preferences.zone==1&&!strcmp(getenv("TZ"),TIME_ZONES[1].rule));save_error=ESP_OK;
 preference.zone=TIME_ZONE_COUNT;assert(time_sync_save(&preference,&ticket)==ESP_ERR_INVALID_ARG);
 network_sample=false;assert(time_sync_request(&ticket)==ESP_OK);step(1);
 assert(state().is_busy&&sync_requests==1);step(3);assert(sync_requests==1&&state().is_busy);
 network_sample=true;step(1);assert(!state().is_busy&&state().completed_ticket==ticket&&state().error==ESP_OK);
 unsigned good_sets=clock_sets;
 for(malformed=1;malformed<=4;malformed++){assert(time_sync_request(&ticket)==ESP_OK);step(1);assert(state().error==ESP_ERR_INVALID_RESPONSE&&clock_sets==good_sets);}
 malformed=0;network_sample=false;assert(time_sync_request(&ticket)==ESP_OK);step(62);assert(state().error==ESP_ERR_TIMEOUT&&!state().is_busy);
 network_sample=true;bridge_alive=false;assert(time_sync_request(&ticket)==ESP_OK);step(1);assert(state().error==ESP_ERR_INVALID_STATE);bridge_alive=true;
 assert(time_sync_manual(1900000200,&ticket)==ESP_OK);step(1);assert(clock_source==SYS_TIME_SOURCE_MANUAL);
 assert(time_sync_manual(1,&ticket)==ESP_ERR_INVALID_ARG);
 failed_releases=3;assert(time_sync_manual(1900000300,&ticket)==ESP_OK);step(1);assert(state().is_busy&&power_holds==1);
 assert(time_sync_manual(1900000400,&ticket)==ESP_ERR_INVALID_STATE);step(3);assert(!power_holds&&!state().is_busy);
 uint8_t response[512];uint16_t length;
 assert(host_time_handle(SPI_ID_TIME_STATUS,NULL,0,response,sizeof(response),&length)==SPI_STATUS_OK&&length==68);
 assert(host_time_handle(SPI_ID_TIME_SAVE,(uint8_t[]){1,0,3,16},4,response,1,&length)==SPI_STATUS_INVALID_ARG&&!state().is_busy);
 assert(host_time_handle(SPI_ID_TIME_SAVE,(uint8_t[]){1,0,3,16},4,response,sizeof(response),&length)==SPI_STATUS_OK);step(1);
 assert(!state().preferences.is_automatic&&state().preferences.zone==16);
 unsigned before=sends;step(35);assert(sends==before);
 for(uint8_t kind=0;kind<2;kind++)for(uint8_t index=0;index<(kind?TIME_ZONE_COUNT:TIME_REGION_COUNT);){
  assert(host_time_handle(SPI_ID_TIME_CATALOG,(uint8_t[]){kind,index},2,response,sizeof(response),&length)==SPI_STATUS_OK);
  assert(response[0]==1&&response[1]==kind&&response[3]==index&&response[4]>0&&response[4]<=8);index+=response[4];
 }
 assert(host_time_handle(SPI_ID_TIME_CATALOG,(uint8_t[]){1,TIME_ZONE_COUNT},2,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 stored[0]=99;assert(time_sync_reload(&ticket)==ESP_OK);step(1);assert(!state().is_ready&&state().error==ESP_ERR_INVALID_RESPONSE);
 assert(time_sync_save(&preference,&ticket)==ESP_ERR_INVALID_ARG);stored[0]=1;
 assert(time_sync_reload(&ticket)==ESP_OK);step(1);assert(state().is_ready&&state().preferences.zone==16);
 pthread_mutex_lock(&step_lock);exit_worker=true;pthread_cond_broadcast(&step_condition);pthread_mutex_unlock(&step_lock);assert(!pthread_join(thread,NULL));
 puts("PASS: real P4 clock worker/Host Link, startup failure, copied preferences, NVS failure/reload, UTC/local separation, sync deadlines, malformed replies, admission and retained power cleanup");
}
