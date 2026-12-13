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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "tos_config.h"
#define ESP_LOGE(tag, ...) ((void)(tag))
static const char *TAG = "CONFIG_TEST";
tos_config_wifi_t g_config_wifi;
tos_config_ble_t g_config_ble;
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NO_MEM 0x101
#define TOS_PATH_CONFIG_WIFI "wifi"
#define TOS_PATH_CONFIG_BLE "ble"
static int writes,write_error;
static int write_string_to_file(const char *path,const char *text) {
 assert(strcmp(path,"wifi")==0||strcmp(path,"ble")==0);
 cJSON *root=cJSON_Parse(text);assert(root);
 if(strcmp(path,"ble")==0){
  assert(strcmp(cJSON_GetObjectItem(root,"name")->valuestring,"Next BLE")==0);
  assert(strcmp(g_config_ble.name,"My Highboy")==0);
  assert(cJSON_IsTrue(cJSON_GetObjectItem(root,"advertising")));
  cJSON_Delete(root);writes++;return write_error;
 }
 cJSON *ap=cJSON_GetObjectItem(root,"ap");
 assert(strcmp(cJSON_GetObjectItem(ap,"ssid")->valuestring,"Next AP")==0);
 assert(strcmp(g_config_wifi.ap.ssid,"Factory")==0);
 cJSON_Delete(root);writes++;return write_error;
}
/* FUNCTIONS */
static unsigned allocations, fail_at;
static void *allocate(size_t size) { return ++allocations == fail_at ? NULL : malloc(size); }
static void check_oom(cJSON *(*serialize)(void)) {
 cJSON_Hooks hooks={.malloc_fn=allocate,.free_fn=free};cJSON_InitHooks(&hooks);
 fail_at=0;allocations=0;cJSON *root=serialize();assert(root);unsigned total=allocations;cJSON_Delete(root);
 for(fail_at=1;fail_at<=total;++fail_at) {allocations=0;root=serialize();assert(root==NULL);}
 cJSON_InitHooks(NULL);
}
int main(void) {
 cJSON *root=cJSON_Parse("{\"enabled\":true,\"ssid\":\"Legacy\"}");assert(root);parse_ble(root);cJSON_Delete(root);
 assert(!g_config_ble.enabled && !strcmp(g_config_ble.name,"Legacy") && g_config_ble.advertising && g_config_ble.max_conn==3);
 root=cJSON_Parse("{\"enabled\":true,\"enabled_by_user\":true,\"name\":\"My Highboy\",\"max_conn\":2,\"advertising\":false}");
 assert(root);parse_ble(root);cJSON_Delete(root);assert(g_config_ble.enabled && !g_config_ble.advertising && g_config_ble.max_conn==2);
 root=serialize_ble();memset(&g_config_ble,0,sizeof(g_config_ble));parse_ble(root);cJSON_Delete(root);
 assert(!strcmp(g_config_ble.name,"My Highboy") && g_config_ble.enabled && !g_config_ble.advertising && g_config_ble.max_conn==2);
 g_config_ble.enabled=false;root=serialize_ble();parse_ble(root);cJSON_Delete(root);assert(!g_config_ble.enabled);
 root=cJSON_Parse("{\"enabled\":true,\"ssid\":\"Factory\",\"password\":\"password\",\"max_conn\":4,\"ip_addr\":\"192.168.4.1\"}");
 parse_wifi(root);cJSON_Delete(root);assert(g_config_wifi.enabled && !strcmp(g_config_wifi.ap.ssid,"Factory") && g_config_wifi.ap.max_conn==4);
 strcpy(g_config_wifi.client.ssid,"external");strcpy(g_config_wifi.client.password,"external-password");
 root=serialize_wifi();memset(&g_config_wifi,0,sizeof(g_config_wifi));parse_wifi(root);cJSON_Delete(root);
 assert(g_config_wifi.enabled && !strcmp(g_config_wifi.ap.ssid,"Factory") && !strcmp(g_config_wifi.client.ssid,"external"));
 assert(!strcmp(g_config_wifi.client.password,"external-password") && !strcmp(g_config_wifi.ap.password,"password"));
 check_oom(serialize_ble);check_oom(serialize_wifi);
 tos_config_wifi_t candidate=g_config_wifi;strcpy(candidate.ap.ssid,"Next AP");
 write_error=-1;assert(tos_config_save_wifi_snapshot(&candidate)==-1&&writes==1);
 write_error=0;assert(tos_config_save_wifi_snapshot(&candidate)==0&&writes==2);
 assert(strcmp(g_config_wifi.ap.ssid,"Factory")==0);
 memset(candidate.ap.ip_addr,'x',sizeof(candidate.ap.ip_addr));
 assert(tos_config_save_wifi_snapshot(&candidate)==ESP_ERR_INVALID_ARG&&writes==2);
 strcpy(candidate.ap.ip_addr,"192.168.4.1");
 cJSON_Hooks hooks={.malloc_fn=allocate,.free_fn=free};cJSON_InitHooks(&hooks);
 allocations=0;fail_at=0;assert(tos_config_save_wifi_snapshot(&candidate)==0);unsigned count=allocations;
 /* Stop before allocations made by the mocked storage parser. */
 unsigned serializer_count;allocations=0;cJSON *snapshot=serialize_wifi_config(&candidate);serializer_count=allocations;cJSON_Delete(snapshot);
 for(fail_at=1;fail_at<=serializer_count+1;++fail_at){allocations=0;int before=writes;assert(tos_config_save_wifi_snapshot(&candidate)==ESP_ERR_NO_MEM&&writes==before);}
 assert(count>serializer_count);cJSON_InitHooks(NULL);
 tos_config_ble_t ble_candidate=g_config_ble;strcpy(ble_candidate.name,"Next BLE");ble_candidate.advertising=true;
 int previous=writes;write_error=-1;
 assert(tos_config_save_ble_snapshot(&ble_candidate)==-1&&writes==previous+1);
 write_error=0;assert(tos_config_save_ble_snapshot(&ble_candidate)==0&&writes==previous+2);
 assert(!g_config_ble.advertising&&strcmp(g_config_ble.name,"My Highboy")==0);
 assert(tos_config_save_ble_snapshot(NULL)==ESP_ERR_INVALID_ARG);
 memset(ble_candidate.name,'x',sizeof(ble_candidate.name));
 assert(tos_config_save_ble_snapshot(&ble_candidate)==ESP_ERR_INVALID_ARG&&writes==previous+2);
 strcpy(ble_candidate.name,"Next BLE");cJSON_InitHooks(&hooks);
 fail_at=0;allocations=0;snapshot=serialize_ble_config(&ble_candidate);serializer_count=allocations;cJSON_Delete(snapshot);
 for(fail_at=1;fail_at<=serializer_count+1;++fail_at){allocations=0;previous=writes;assert(tos_config_save_ble_snapshot(&ble_candidate)==ESP_ERR_NO_MEM&&writes==previous);}
 cJSON_InitHooks(NULL);
 puts("PASS: real cJSON radio preferences, legacy BLE-off migration, names/limits/visibility, Wi-Fi factory/nested formats and every serializer allocation failure");
}
