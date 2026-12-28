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
#include "quartermaster_upload.h"
#include "quartermaster_preferences.h"
#include "host_link_quartermaster.h"
#include "spi_protocol.h"
#include "cJSON.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "quartermaster_node.h"
static qm_node_view_t node_view={.version=1,.owner=2};
void quartermaster_node_snapshot(qm_node_view_t *out){*out=node_view;}
esp_err_t quartermaster_node_control(quartermaster_owner_t owner,unsigned action,unsigned value){
 (void)owner;(void)action;(void)value;return ESP_OK;
}
void quartermaster_node_cancel(quartermaster_owner_t owner){(void)owner;}
void quartermaster_node_keepalive(void){}
static qm_snapshot_t view;
static qm_credentials_status_t keys = {.available = true};
static unsigned key_writes;
static unsigned theme_id;
unsigned quartermaster_preferences_theme(void) { return theme_id; }
esp_err_t quartermaster_preferences_set_theme(unsigned theme) {
 if (theme >= QM_THEME_COUNT) return ESP_ERR_INVALID_ARG; theme_id=theme; return ESP_OK;
}
esp_err_t quartermaster_preferences_status(qm_credentials_status_t *out) { *out = keys; return ESP_OK; }
esp_err_t quartermaster_preferences_set(qm_credential_t field, const char *value, size_t length) {
 assert(qm_credentials_valid(field,value,length)); key_writes++;
 if(length)keys.present|=1U<<field;else keys.present&=~(1U<<field);
 return ESP_OK;
}
static bool active,allocation_failure;
static unsigned calls,polls;
static quartermaster_owner_t expected_owner=QUARTERMASTER_OWNER_COMPANION;
static esp_err_t control_error;
static quartermaster_control_t last_control;
void *heap_caps_malloc(size_t bytes,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return allocation_failure?NULL:malloc(bytes);}
int64_t esp_timer_get_time(void){return 1000000;}
bool quartermaster_service_active(void){return active;}
quartermaster_owner_t quartermaster_service_owner(void){return QUARTERMASTER_OWNER_COMPANION;}
void quartermaster_service_keepalive(void){polls++;}
void quartermaster_service_snapshot(qm_snapshot_t *out){*out=view;}
esp_err_t quartermaster_service_start(quartermaster_owner_t owner){assert(owner==expected_owner);calls++;return control_error;}
esp_err_t quartermaster_service_control(quartermaster_owner_t owner,quartermaster_control_t control){assert(owner==expected_owner);calls++;last_control=control;return control_error;}
static uint8_t response[1024];
static uint16_t length;
static cJSON *request(uint16_t command,uint8_t page){
 assert(host_quartermaster_handle(command,&page,1,response,sizeof(response),&length)==SPI_STATUS_OK);
 assert(length>0&&length<sizeof(response)&&response[length]==0);
 cJSON *json=cJSON_Parse((char *)response);assert(json);return json;
}
static void *fail_json(size_t size){(void)size;return NULL;}
static qm_upload_view_t upload_view;
void quartermaster_upload_snapshot(qm_upload_view_t *out){*out=upload_view;}
void quartermaster_upload_keepalive(void){}
esp_err_t quartermaster_upload_list(quartermaster_owner_t owner,uint32_t after){upload_view.owner=owner;upload_view.cursor=after;return ESP_OK;}
esp_err_t quartermaster_upload_start(quartermaster_owner_t owner,uint32_t id,qm_site_t site){upload_view.owner=owner;upload_view.file_id=id;upload_view.site=site;return ESP_OK;}
esp_err_t quartermaster_upload_cancel(quartermaster_owner_t owner){(void)owner;upload_view.busy=false;return ESP_OK;}
int main(void){
 active=true;view.running=view.storage_ok=view.has_fix=true;view.gps_baud=9600;
 view.fix.latitude=40;view.fix.longitude=-74;view.fix.satellites=9;
 view.wifi_unique=UINT32_MAX;view.ble_unique=UINT32_MAX;
 memset(view.message,'"',sizeof(view.message)-1);
 cJSON *json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,0);
 assert(cJSON_GetObjectItem(json,"version")->valueint==1);
 assert(cJSON_GetObjectItem(json,"wifi_unique")->valuedouble==UINT32_MAX);
 assert(cJSON_GetObjectItem(json,"latitude")->valuedouble==40);
 cJSON_Delete(json);
 view.alerts_count=1;qm_alert_t *alert=&view.alerts[0];
 alert->id=7;alert->observation.source=QM_BLE;alert->observation.rssi=-42;
 strcpy(alert->observation.name,"quoted \" name <tag>");
 strcpy(alert->match.reason,"Received manufacturer evidence");
 alert->match.category=QM_CUSTOM_CATEGORY;alert->located=true;alert->fix=view.fix;
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,1);
 assert(!strcmp(cJSON_GetObjectItem(json,"name")->valuestring,alert->observation.name));
 assert(cJSON_GetObjectItem(json,"id")->valueint==7);cJSON_Delete(json);
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,8);assert(cJSON_GetArraySize(json)==0);cJSON_Delete(json);
 view.recent_count=1;view.recent[0]=alert->observation;
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,9);assert(cJSON_GetObjectItem(json,"source")->valueint==QM_BLE);cJSON_Delete(json);
 for(uint8_t action=0;action<=4;action++){
  json=request(SPI_ID_HOST_QUARTERMASTER_CONTROL,action);cJSON_Delete(json);
  if(action)assert(last_control==(quartermaster_control_t)(action-1));
 }
 assert(calls==5&&polls==9);
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,17);
 assert(cJSON_GetObjectItem(json,"present")->valueint==0);cJSON_Delete(json);
 uint8_t key_request[]={5,1,'s','e','c','r','e','t','-','f','i','x','t','u','r','e'};
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,key_request,sizeof(key_request),response,sizeof(response),&length)==SPI_STATUS_OK);
 assert(key_writes==1&&keys.present==2&&strstr((char *)response,"secret")==NULL);
 assert(strstr((char *)response,"\"upload_supported\":true")!=NULL);
 key_request[3]=0;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,key_request,sizeof(key_request),response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG&&key_writes==1);
 key_request[1]=4;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,key_request,2,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG&&key_writes==1);
 key_request[1]=1;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,key_request,2,response,sizeof(response),&length)==SPI_STATUS_OK&&keys.present==0);
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,18);
 assert(cJSON_IsArray(cJSON_GetObjectItem(json,"logs")));cJSON_Delete(json);
 uint8_t upload_request[]={7,2,0x78,0x56,0x34,0x12};
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,upload_request,sizeof(upload_request),response,sizeof(response),&length)==SPI_STATUS_OK);
 assert(upload_view.site==2 && upload_view.file_id==0x12345678);
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,upload_request,5,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,19);assert(cJSON_GetObjectItem(json,"owner")->valueint==2);cJSON_Delete(json);
 memset(view.sdr.spectrum,100,sizeof(view.sdr.spectrum));view.sdr.blocks=UINT32_MAX;view.sdr.dropped=UINT32_MAX;
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,20);assert(cJSON_GetArraySize(cJSON_GetObjectItem(json,"spectrum"))==64);cJSON_Delete(json);
 view.lora.recent_count=1;view.lora.recent[0].length=255;memset(view.lora.recent[0].bytes,255,255);
 view.lora.recent[0].source=view.lora.recent[0].destination=view.lora.recent[0].packet_id=UINT32_MAX;
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,21);assert(strlen(cJSON_GetObjectItem(json,"bytes")->valuestring)==510);cJSON_Delete(json);
 view.sdr.aircraft_count=16;view.sdr.aircraft[15].has_position=true;view.sdr.aircraft[15].latitude=-89.99999;view.sdr.aircraft[15].longitude=-179.99999;view.sdr.aircraft[15].icao=0xffffff;strcpy(view.sdr.aircraft[15].callsign,"<quoted>");
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,40);assert(cJSON_GetObjectItem(json,"icao")->valueint==0xffffff);assert(cJSON_GetObjectItem(json,"latitude")->valuedouble==-89.99999);cJSON_Delete(json);
 uint8_t radio_request[]={9,3};
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,radio_request,2,response,sizeof(response),&length)==SPI_STATUS_OK);
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,radio_request,1,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 radio_request[1]=11;assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,radio_request,2,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 uint8_t theme_request[]={11,QM_THEME_LIGHT};
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,theme_request,2,response,sizeof(response),&length)==SPI_STATUS_OK);
 assert(theme_id==QM_THEME_LIGHT);json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,41);assert(cJSON_GetObjectItem(json,"theme")->valueint==QM_THEME_LIGHT);cJSON_Delete(json);
 theme_request[1]=QM_THEME_COUNT;assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,theme_request,2,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 json=request(SPI_ID_HOST_QUARTERMASTER_STATUS,42);assert(cJSON_IsArray(cJSON_GetObjectItem(json,"cores")));cJSON_Delete(json);
 uint8_t node_request[]={12,QM_NODE_START,QM_NODE_BISCUIT};
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,node_request,3,response,sizeof(response),&length)==SPI_STATUS_OK);
 node_request[1]=QM_NODE_PAIR;node_request[2]=4;assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,node_request,3,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 uint8_t payload=43;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_STATUS,&payload,1,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG&&length==0);
 payload=0;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_STATUS,&payload,2,response,sizeof(response),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_STATUS,&payload,1,response,12,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_quartermaster_handle(0xffff,&payload,1,response,sizeof(response),&length)==SPI_STATUS_UNSUPPORTED);
 control_error=ESP_ERR_INVALID_STATE;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,&payload,1,response,sizeof(response),&length)==SPI_STATUS_BUSY);
 control_error=ESP_ERR_NO_MEM;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_CONTROL,&payload,1,response,sizeof(response),&length)==SPI_STATUS_ERROR);
 allocation_failure=true;
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_STATUS,&payload,1,response,sizeof(response),&length)==SPI_STATUS_ERROR&&length==0);
 allocation_failure=false;cJSON_Hooks hooks={fail_json,free};cJSON_InitHooks(&hooks);
 assert(host_quartermaster_handle(SPI_ID_HOST_QUARTERMASTER_STATUS,&payload,1,response,sizeof(response),&length)==SPI_STATUS_ERROR&&length==0);
 cJSON_InitHooks(NULL);
 puts("PASS: real Host Link handler JSON, paging, command mapping, bounds, busy and allocation failures");
 return 0;
}
