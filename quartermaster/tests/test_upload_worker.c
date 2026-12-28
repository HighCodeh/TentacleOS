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
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(path) _mkdir(path)
#define RMDIR(path) _rmdir(path)
#else
#include <unistd.h>
#define MKDIR(path) mkdir(path,0700)
#define RMDIR(path) rmdir(path)
#endif
#define QM_UPLOAD_ROOT "upload-worker-fixture"
#include "../../firmware_p4/components/Service/quartermaster/quartermaster_upload.c"
static uint32_t clock_ms=1000,bytes_read;
static unsigned sd_users,mode,steps,starts,cancels;
static bool sd_busy,keys_missing,task_fail,alloc_fail;
static unsigned power_users;
esp_err_t power_manager_no_sleep_acquire(void){power_users++;return ESP_OK;}
void power_manager_no_sleep_release(void){assert(power_users);power_users--;}
static qm_upload_wire_t remote;
static qm_upload_begin_t request;
static void (*pending_worker)(void *);
static const char CSV[]="WigleWifi-1.6,appRelease=fixture\nMAC,SSID,AuthMode,FirstSeen,Channel,RSSI,CurrentLatitude,CurrentLongitude\n02:00:00:00:00:01,Fixture,[WPA2],2026-12-19 12:00:00,6,-42,40,-74\n";
static void write_fixture(const char *path,const char *text){FILE *f=fopen(path,"wb");assert(f);assert(fwrite(text,1,strlen(text),f)==strlen(text));assert(!fclose(f));}
int64_t esp_timer_get_time(void){return (int64_t)clock_ms*1000;}
uint32_t esp_random(void){return 42;}
void *heap_caps_calloc(size_t count,size_t width,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return alloc_fail?NULL:calloc(count,width);}
bool quartermaster_storage_acquire(void){if(sd_busy)return false;sd_users++;return true;}
void quartermaster_storage_release(void){assert(sd_users);sd_users--;}
bool vfs_sdcard_is_mounted(void){return true;}
int usb_msc_get_state(void){return USB_MSC_IDLE;}
void led_signal_info(void){}void led_signal_error(void){}void led_signal_warning(void){}
esp_err_t quartermaster_preferences_read(qm_credential_t field,char *out,size_t capacity){
 assert(field<QM_CREDENTIAL_COUNT&&capacity==QM_UPLOAD_KEY_BYTES);if(keys_missing)return ESP_ERR_NOT_FOUND;strcpy(out,"fixture-key");return ESP_OK;
}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int priority,void *handle,int core,unsigned caps){
 (void)name;(void)arg;(void)handle;assert(stack==8192&&priority==SYS_PRIO_BACKGROUND_LO&&core==SYS_CORE_RADIO&&(caps&MALLOC_CAP_SPIRAM));pending_worker=fn;return task_fail?0:pdPASS;
}
void vTaskDeleteWithCaps(void *argument){assert(!argument);}
void vTaskDelay(uint32_t delay){clock_ms+=delay;assert(++steps<100);if(mode==2)quartermaster_upload_cancel(QUARTERMASTER_OWNER_NATIVE);if(mode==3)clock_ms+=31000;}
esp_err_t spi_bridge_send_command(spi_id_t op,const uint8_t *payload,uint8_t length,spi_header_t *response,uint8_t *out,size_t capacity,uint32_t timeout){
 assert(sd_users&&timeout==500);response->length=capacity;
 if(op==SPI_ID_QM_UPLOAD_BEGIN){assert(length==sizeof(request));memcpy(&request,payload,length);starts++;remote=(qm_upload_wire_t){.token=request.token,.active=true,.state=QM_UPLOAD_PREPARING};}
 else if(op==SPI_ID_QM_UPLOAD_KEY){const qm_upload_chunk_t *key=(const qm_upload_chunk_t *)payload;assert(key->length==11&&!memcmp(key->data,"fixture-key",11));}
 else if(op==SPI_ID_QM_UPLOAD_OPEN){remote.state=QM_UPLOAD_SENDING;}
 else if(op==SPI_ID_QM_UPLOAD_STATUS){
  if(remote.sent==request.bytes&&remote.state==QM_UPLOAD_SENDING){remote.state=mode==1?QM_UPLOAD_FAILED:QM_UPLOAD_ACCEPTED;remote.error=mode==1?QM_UPLOAD_AUTH:0;remote.http_status=mode==1?401:200;}
  qm_upload_wire_t copy=remote;if(mode==4)memset(copy.receipt,'a',sizeof(copy.receipt));
  memcpy(out,&copy,capacity);
 }
 else if(op==SPI_ID_QM_UPLOAD_DATA){const qm_upload_chunk_t *chunk=(const qm_upload_chunk_t *)payload;
  assert(chunk->offset==bytes_read&&chunk->length<=sizeof(CSV)-1-bytes_read&&!memcmp(chunk->data,CSV+bytes_read,chunk->length));
  if(mode!=2&&mode!=3){bytes_read+=chunk->length;remote.sent=remote.accepted=bytes_read;}
  else return ESP_ERR_INVALID_STATE;
 }
 else if(op==SPI_ID_QM_UPLOAD_CANCEL){cancels++;remote.active=false;}
 else assert(false);
 return ESP_OK;
}
static void reset(void){assert(!s_view.busy&&sd_users==1&&!power_users);mode=steps=starts=cancels=bytes_read=0;sd_busy=keys_missing=task_fail=alloc_fail=false;memset(&remote,0,sizeof(remote));}
static qm_upload_view_t run(unsigned owner){
 assert(quartermaster_upload_start(owner,1,QM_SITE_WIGLE)==ESP_OK);assert(quartermaster_upload_start(owner,1,QM_SITE_WIGLE)==ESP_ERR_INVALID_STATE);
 assert(quartermaster_upload_cancel(owner==QUARTERMASTER_OWNER_NATIVE?QUARTERMASTER_OWNER_COMPANION:QUARTERMASTER_OWNER_NATIVE)==ESP_ERR_INVALID_STATE);
 pending_worker(NULL);qm_upload_view_t view;quartermaster_upload_snapshot(&view);assert(!view.busy&&!view.upload.active&&sd_users==1);return view;
}
int main(void){
 assert(!MKDIR(QM_UPLOAD_ROOT));assert(!MKDIR(QM_UPLOAD_ROOT "/00000001"));
 write_fixture(QM_UPLOAD_ROOT "/00000001/summary.json","{\"storage_errors\":0,\"located_rows\":1}");write_fixture(QM_UPLOAD_ROOT "/00000001/wigle.csv",CSV);
 sd_users=1;
 reset();assert(quartermaster_upload_list(0,0)==ESP_OK);pending_worker(NULL);assert(s_view.count==1&&sd_users==1);
 reset();qm_upload_view_t view=run(0);assert(view.upload.state==QM_UPLOAD_ACCEPTED&&view.upload.sent==strlen(CSV)&&cancels==1);
 reset();mode=1;view=run(0);assert(view.upload.state==QM_UPLOAD_FAILED&&view.upload.error==QM_UPLOAD_AUTH);
 reset();mode=2;view=run(0);assert(view.upload.state==QM_UPLOAD_CANCELLED&&cancels==1);
 reset();mode=3;view=run(1);assert(view.upload.state==QM_UPLOAD_CANCELLED&&cancels==1);
 reset();mode=4;view=run(0);assert(view.upload.state==QM_UPLOAD_FAILED&&view.upload.error==QM_UPLOAD_REPLY);
 reset();keys_missing=true;view=run(0);assert(view.upload.error==QM_UPLOAD_KEYS&&!starts);
 reset();alloc_fail=true;view=run(0);assert(view.upload.error==QM_UPLOAD_KEYS&&!starts);
 reset();sd_busy=true;view=run(0);assert(view.upload.error==QM_UPLOAD_STORAGE&&!starts);
 reset();sd_busy=true;assert(quartermaster_upload_list(0,0)==ESP_OK);pending_worker(NULL);assert(s_view.count==0&&s_view.list_error==QM_UPLOAD_STORAGE);
 reset();task_fail=true;assert(quartermaster_upload_start(0,1,0)==ESP_ERR_NO_MEM&&!s_view.busy);
 reset();view=run(QUARTERMASTER_OWNER_CONSOLE);assert(view.owner==QUARTERMASTER_OWNER_CONSOLE&&view.upload.state==QM_UPLOAD_ACCEPTED);
 assert(quartermaster_upload_start(QUARTERMASTER_OWNER_NONE,1,QM_SITE_WIGLE)==ESP_ERR_INVALID_ARG);
 remove(QM_UPLOAD_ROOT "/00000001/upload-0.jsonl");remove(QM_UPLOAD_ROOT "/00000001/summary.json");remove(QM_UPLOAD_ROOT "/00000001/wigle.csv");assert(!RMDIR(QM_UPLOAD_ROOT "/00000001"));assert(!RMDIR(QM_UPLOAD_ROOT));
 puts("PASS: production P4 worker, key handoff, real CSV streaming and receipts, shared SD lease, owner cancellation/expiry, invalid wire reply and resource failures");return 0;
}
