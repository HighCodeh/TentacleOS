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
#include <string.h>
#include "../../firmware_p4/components/Service/quartermaster/quartermaster_node.c"
static void (*task)(void *);static res_request_t request;
static unsigned expected_kind;
static unsigned mode,delays,leases,grants,starts,stops,pairs;static uint32_t now;
static bool task_fail,drive_active,remote_active;
static quartermaster_owner_t fixture_owner=QUARTERMASTER_OWNER_NATIVE;
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int prio,void *handle,int core,unsigned caps){
 (void)name;(void)arg;(void)handle;assert(stack==4096&&prio==SYS_PRIO_BACKGROUND&&core==SYS_CORE_RADIO&&(caps&MALLOC_CAP_SPIRAM));if(task_fail)return 0;task=fn;return pdPASS;
}
void vTaskDeleteWithCaps(void *p){assert(!p);}
int64_t esp_timer_get_time(void){return (int64_t)now*1000;}
const char *esp_err_to_name(esp_err_t e){(void)e;return "fixture";}
void led_signal_info(void){}void led_signal_warning(void){}void led_signal_error(void){}
bool quartermaster_service_active(void){return drive_active;}
esp_err_t power_manager_no_sleep_acquire(void){if(mode==1)return ESP_FAIL;leases++;return ESP_OK;}
void power_manager_no_sleep_release(void){assert(leases==1);leases--;}
esp_err_t resource_acquire(const res_request_t *r,res_handle_t *handle){assert(!r->allow_preempt&&r->id==RES_WIFI);request=*r;if(mode==2)return ESP_ERR_INVALID_STATE;grants++;*handle=1;return ESP_OK;}
esp_err_t resource_release(res_handle_t handle){assert(handle==1&&grants==1&&!remote_active);grants--;return ESP_OK;}
bool resource_handle_valid(res_handle_t handle){assert(handle==1);return grants==1;}
void vTaskDelay(uint32_t ms){
 now+=(mode==6||mode==8)?31000:ms;delays++;assert(delays<10);
 if(delays==1&&mode==7)request.on_revoke(request.user);
 else if(delays==1&&mode!=6){
   assert(quartermaster_node_control(QUARTERMASTER_OWNER_COMPANION,QM_NODE_STOP,0)==ESP_ERR_INVALID_STATE);
   assert(quartermaster_node_control(fixture_owner,QM_NODE_PAIR,0)==ESP_OK);
 }else if(delays==2&&mode!=6)quartermaster_node_cancel(fixture_owner);
}
esp_err_t spi_bridge_send_command(spi_id_t id,const uint8_t *p,uint8_t length,spi_header_t *response,uint8_t *out,size_t capacity,uint32_t timeout){
 assert(grants==1&&leases==1&&capacity==sizeof(qm_node_view_t)&&timeout==1000);
 if(id==SPI_ID_WIFI_QM_NODE_CONTROL){assert(length==2);
   if(p[0]==QM_NODE_START){assert(p[1]==expected_kind);starts++;if(mode==3)return ESP_ERR_NOT_SUPPORTED;if(mode==4){remote_active=true;return ESP_ERR_TIMEOUT;}remote_active=true;}
   else if(p[0]==QM_NODE_STOP){stops++;if(mode==4&&stops==1)return ESP_ERR_TIMEOUT;remote_active=false;}
   else {assert(p[0]==QM_NODE_PAIR);pairs++;}
 }else assert(id==SPI_ID_WIFI_QM_NODE_STATUS&&!length);
 qm_node_view_t view={.version=1,.state=remote_active?QM_NODE_CHOOSE:QM_NODE_OFF,.active=remote_active};
 memcpy(out,&view,sizeof(view));response->length=sizeof(view);return ESP_OK;
}
static void reset(unsigned test){expected_kind=0;mode=test;delays=leases=grants=starts=stops=pairs=0;now=0;task=NULL;task_fail=drive_active=remote_active=false;memset(&s_view,0,sizeof(s_view));atomic_store(&s_active,false);atomic_store(&s_stop,false);}
int main(void){
 for(unsigned i=0;i<8;i++){
   reset(i);quartermaster_owner_t owner=i==6?QUARTERMASTER_OWNER_COMPANION:QUARTERMASTER_OWNER_NATIVE;
   assert(quartermaster_node_control(owner,QM_NODE_START,QM_NODE_JCMK)==ESP_OK&&task);
   assert(quartermaster_node_control(owner,QM_NODE_START,QM_NODE_JCMK)==ESP_ERR_INVALID_STATE);
   task(NULL);assert(!leases&&!grants&&!remote_active&&!atomic_load(&s_active));
   if(i==3)assert(starts==1&&!stops);if(i==4)assert(stops==2);
   if(i==0)assert(pairs==1&&stops==1);
 }
 reset(0);task_fail=true;assert(quartermaster_node_control(0,QM_NODE_START,0)==ESP_ERR_NO_MEM&&!atomic_load(&s_active));
 reset(0);drive_active=true;assert(quartermaster_node_control(0,QM_NODE_START,0)==ESP_ERR_INVALID_STATE&&!task);
 reset(0);expected_kind=1;assert(quartermaster_node_control(0,QM_NODE_START,QM_NODE_BISCUIT)==ESP_OK&&task);task(NULL);assert(starts==1&&stops==1&&!remote_active&&!leases&&!grants);
 assert(quartermaster_node_control(0,QM_NODE_PAIR,4)==ESP_ERR_INVALID_STATE);
 reset(8);fixture_owner=QUARTERMASTER_OWNER_CONSOLE;assert(quartermaster_node_control(fixture_owner,QM_NODE_START,0)==ESP_OK);task(NULL);assert(pairs==1&&stops==1&&!leases&&!grants);
 assert(quartermaster_node_control(QUARTERMASTER_OWNER_NONE,QM_NODE_START,0)==ESP_ERR_INVALID_ARG);
 puts("PASS: node worker power/radio leases, own/foreign stop, pairing, disconnect lease, preemption, ambiguous start, cleanup retry, allocation failure and Biscuit lifecycle");
}
