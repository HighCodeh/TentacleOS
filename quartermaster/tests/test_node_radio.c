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
#include "../../firmware_c5/components/Service/spi_bridge/quartermaster_node_radio.c"
static unsigned family,scan_channel;
static unsigned failure,allocations,delays,now_ms,claims,wifi_leases,initialized,deinits,ends,scans,tx;
static bool task_failure;static void (*task)(void *);static esp_now_recv_cb_t callback;
static esp_now_send_cb_t send_callback;
void *heap_caps_calloc(size_t n,size_t size,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return ++allocations==failure?NULL:calloc(n,size);}
void *heap_caps_malloc(size_t n,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return ++allocations==failure?NULL:malloc(n);}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int prio,void *handle,int core,unsigned caps){
 (void)name;(void)arg;(void)handle;assert(stack==6144&&prio==SYS_PRIO_BACKGROUND&&core==0&&(caps&MALLOC_CAP_SPIRAM));if(task_failure)return 0;task=fn;return pdPASS;
}
void vTaskDeleteWithCaps(void *p){assert(!p);}
int64_t esp_timer_get_time(void){return (int64_t)now_ms*1000;}
uint32_t esp_random(void){return 0x12345678;}
const char *esp_err_to_name(esp_err_t e){(void)e;return "fixture";}
QueueHandle_t xQueueCreateStatic(size_t n,size_t width,uint8_t *bytes,StaticQueue_t *q){if(failure==4)return NULL;*q=(StaticQueue_t){.bytes=bytes,.width=width,.capacity=n,.alive=true};return q;}
int xQueueSend(QueueHandle_t q,const void *p,uint32_t wait){(void)wait;assert(q->alive);if(q->count==q->capacity)return 0;memcpy(q->bytes+(q->head+q->count)%q->capacity*q->width,p,q->width);q->count++;return pdTRUE;}
int xQueueReceive(QueueHandle_t q,void *p,uint32_t wait){(void)wait;assert(q->alive);if(!q->count)return 0;memcpy(p,q->bytes+q->head*q->width,q->width);q->head=(q->head+1)%q->capacity;q->count--;return pdTRUE;}
void vQueueDelete(QueueHandle_t q){assert(!initialized&&!wifi_leases);q->alive=false;}
bool service_esp_now_external_acquire(void){if(failure==5)return false;claims++;return true;}
void service_esp_now_external_release(void){assert(claims==1&&!initialized&&!wifi_leases);claims--;}
esp_err_t wifi_service_node_begin(void){assert(claims==1);wifi_leases++;return failure==6?ESP_FAIL:ESP_OK;}
esp_err_t wifi_service_node_end(void){ends++;if(failure==10&&ends==1)return ESP_ERR_TIMEOUT;wifi_leases=0;return ESP_OK;}
esp_err_t esp_now_init(void){if(failure==7)return ESP_FAIL;initialized++;return ESP_OK;}
esp_err_t esp_now_deinit(void){assert(claims&&wifi_leases&&initialized&&s_queue);deinits++;if(failure==9&&deinits==1)return ESP_ERR_TIMEOUT;initialized=0;callback=NULL;return ESP_OK;}
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t cb){if(failure==8)return ESP_FAIL;callback=cb;return ESP_OK;}
esp_err_t esp_now_register_send_cb(esp_now_send_cb_t cb){if(failure==11)return ESP_FAIL;send_callback=cb;return ESP_OK;}
esp_err_t esp_now_del_peer(const uint8_t *mac){(void)mac;return ESP_OK;}
bool esp_now_is_peer_exist(const uint8_t *mac){(void)mac;return false;}
esp_err_t esp_now_add_peer(const esp_now_peer_info_t *peer){assert(peer->channel==6&&!peer->encrypt);return ESP_OK;}
esp_err_t esp_now_send(const uint8_t *mac,const uint8_t *p,size_t n){(void)mac;assert(initialized&&n<=222&&!memcmp(p,"ENOW",4));tx++;send_callback(NULL,ESP_NOW_SEND_SUCCESS);return ESP_OK;}
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *scan,bool wait){assert(wait&&scan->scan_type==WIFI_SCAN_TYPE_PASSIVE&&scan->scan_time.passive==120);scan_channel=scan->channel;scans++;return ESP_OK;}
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *count,wifi_ap_record_t *records){assert(*count==16);*count=1;memset(records,0,sizeof(*records));records[0].bssid[0]=2;records[0].primary=scan_channel;records[0].rssi=-45;strcpy((char *)records[0].ssid,"Fixture");return ESP_OK;}
esp_err_t esp_wifi_clear_ap_list(void){return ESP_OK;}
esp_err_t esp_wifi_set_channel(uint8_t ch,int second){assert(ch==6&&!second);return ESP_OK;}
static spi_status_t control(unsigned action,unsigned value){uint8_t p[2]={action,value},out[255],length=0;return quartermaster_node_radio_command(SPI_ID_WIFI_QM_NODE_CONTROL,p,2,out,&length);}
void vTaskDelay(uint32_t ms){
 (void)ms;now_ms+=250;delays++;assert(delays<20);
 if(callback){
   const uint8_t mac[]={2,0,0,0,0,1};wifi_pkt_rx_ctrl_t ctrl={.rssi=-45};esp_now_recv_info_t info={.src_addr=mac,.rx_ctrl=&ctrl};
   if(delays==1){uint8_t p[212]={0};memcpy(p,"ENOW",4);p[4]=2;const char *reply=family?"encrypt=0;nodecfg=1":"DELIVERY=2";p[9]=strlen(reply);memcpy(p+11,reply,p[9]);callback(&info,p,sizeof(p));}
   if(delays==2)assert(control(QM_NODE_PAIR,0)==SPI_STATUS_OK);
   if(delays==3){
     if(family){uint8_t p[212]={0};memcpy(p,"ENOW",4);p[4]=5;p[9]=1;p[11]=1;callback(&info,p,sizeof(p));
       memset(p+5,0,207);p[4]=10;const char *plan="channels=1,36;dwell=120";p[9]=strlen(plan);memcpy(p+11,plan,p[9]);callback(&info,p,sizeof(p));
     }else {const uint8_t p[]={69,78,79,87,5,1,0,1,0,39};callback(&info,p,sizeof(p));}
   }
 }
 if(delays>=12)atomic_store(&s_stop,true);
}
int main(void){
 for(family=0;family<QM_NODE_KIND_COUNT;family++)for(unsigned i=0;i<=11;i++){
   failure=i;allocations=delays=now_ms=claims=wifi_leases=initialized=deinits=ends=scans=tx=0;task=NULL;callback=NULL;task_failure=false;
   memset(&s_view,0,sizeof(s_view));atomic_store(&s_active,false);
   assert(control(QM_NODE_START,family)==SPI_STATUS_OK&&task);
   assert(control(QM_NODE_START,family)==SPI_STATUS_BUSY);
   task(NULL);assert(!claims&&!wifi_leases&&!initialized&&!s_queue&&!quartermaster_node_radio_active());
   if(i==0)assert(scans&&tx&&s_view.observed&&s_view.sent);
   if(i==9)assert(deinits==2);if(i==10)assert(ends==2);
 }
 family=QM_NODE_JCMK;task_failure=true;assert(control(QM_NODE_START,family)==SPI_STATUS_ERROR&&!quartermaster_node_radio_active());
 assert(control(QM_NODE_START,QM_NODE_KIND_COUNT)==SPI_STATUS_INVALID_ARG);
 assert(control(QM_NODE_PAIR,4)==SPI_STATUS_INVALID_ARG);
 puts("PASS: C5 node PSRAM/queue/claim/start/callback failures, passive scanning, core selection, shared radio isolation and retained cleanup on driver failures");
}
