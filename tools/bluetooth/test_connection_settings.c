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
#include <stdbool.h>
#include <string.h>
#include "connection_settings.h"

#define ESP_OK 0
#define ESP_FAIL (-1)
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define SPI_ID_SYSTEM_STATUS 1
#define pdMS_TO_TICKS(ms) (ms)
typedef struct {uint16_t length;} spi_header_t;
typedef struct {uint8_t wifi_active,wifi_connected,bt_running,bt_initialized;} spi_system_status_t;
static spi_system_status_t hardware;
static unsigned queries;
static int query_error, query_length = sizeof(hardware);
static bool stuck_radio;
static int64_t now = 1;
static int64_t esp_timer_get_time(void){return now;}
static void vTaskDelay(unsigned ticks){now += ticks * 1000;}
static esp_err_t spi_bridge_send_command(int id,const void *data,unsigned length,
 spi_header_t *header,void *reply,unsigned capacity,unsigned timeout){
 ++queries;
 assert(id==SPI_ID_SYSTEM_STATUS && capacity>sizeof(hardware));
 header->length=query_length;memcpy(reply,&hardware,sizeof(hardware));return query_error;
}
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define pdPASS 1
#define TOS_PATH_CONFIG_WIFI "wifi"
#define TOS_PATH_CONFIG_BLE "ble"
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))

tos_config_wifi_t g_config_wifi;
tos_config_ble_t g_config_ble;
static bool allocation_failure, task_failure;
static int save_error, wifi_error, stop_error, start_error, config_error, adv_error;
static unsigned saves, stops, starts, advertisements, signals, wifi_applies;
static void (*worker)(void *);
static void *request_data;
static void *heap_caps_calloc(size_t count, size_t size, int caps) {
  assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return allocation_failure ? NULL : calloc(count, size);
}
static int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *name, int stack,
                                          void *arg, int priority, void *handle, int core, int caps) {
  assert(priority == SYS_PRIO_SERVICE_LO && core == SYS_CORE_RADIO && caps == MALLOC_CAP_SPIRAM);
  if (task_failure) return 0;
  assert(worker == NULL);
  worker = fn;
  request_data = arg;
  return 1;
}
static void vTaskDeleteWithCaps(void *task) { assert(task == NULL); }
static int wifi_service_save_ap_config(const char *name, const char *password, unsigned clients,
                                       const char *ip, bool enabled) {
  ++wifi_applies;
  assert(strlen(name) <= 32 && strlen(password) <= 63 && clients >= 1 && clients <= 8);
  if(!wifi_error && !stuck_radio)hardware.wifi_active=enabled;
  return wifi_error;
}
static wifi_region_state_t hardware_region = {.code="BR",.first_channel=1,.channel_count=13,.channel_mask=0x03effffe};
static int region_error, region_queries, region_applies;
static bool region_interleave;
static int wifi_service_get_region(wifi_region_state_t *out) {
  ++region_queries; if(!region_error)*out=hardware_region;
  if(region_interleave){region_interleave=false;assert(connection_settings_request_region("BR")==ESP_OK);}
  return region_error;
}
static int wifi_service_set_region(const char *code,wifi_region_state_t *out) {
  ++region_applies; if(region_error)return region_error;
  memcpy(hardware_region.code,code,WIFI_REGION_CODE_SIZE);hardware_region.is_auto=false;
  *out=hardware_region;return 0;
}
static int bluetooth_service_deinit(void) { ++stops; if(!stop_error && !stuck_radio)hardware.bt_initialized=hardware.bt_running=0; return stop_error; }
static int bluetooth_service_start(void) { ++starts; if(!start_error && !stuck_radio)hardware.bt_initialized=hardware.bt_running=1; return start_error; }
static int bluetooth_service_save_announce_config(const char *name, unsigned clients) {
  assert(strlen(name) <= 29 && clients >= 1 && clients <= 3);
  return config_error;
}
static int bluetooth_service_start_advertising(void) { ++advertisements; return adv_error; }
int tos_config_save(const char *path, const char *module) { ++saves; return save_error; }
int tos_config_save_ble_snapshot(const tos_config_ble_t *config) { assert(strcmp(g_config_ble.name,config->name)!=0); ++saves; return save_error; }
int tos_config_save_wifi_snapshot(const tos_config_wifi_t *config) { assert(strcmp(g_config_wifi.ap.ssid,config->ap.ssid)!=0); ++saves; return save_error; }
static void led_signal_info(void) { ++signals; }
static void led_signal_error(void) { ++signals; }
/* PRODUCTION */

static connection_settings_status_t finish(void) {
  assert(worker != NULL);
  worker(request_data);
  worker = NULL;
  request_data = NULL;
  connection_settings_status_t status;
  connection_settings_get_status(&status);
  assert(!status.is_busy && status.has_result);
  return status;
}

int main(void) {
  tos_config_wifi_t wifi = {.enabled=true, .ap={.ssid="Highboy", .password="12345678", .max_conn=4, .ip_addr="192.168.4.1"}};
  tos_config_ble_t ble = {.enabled=true, .advertising=true, .name="Highboy", .max_conn=3};
  assert(connection_settings_validate_wifi(NULL) == ESP_ERR_INVALID_ARG);
  strcpy(wifi.ap.password,"short");
  assert(connection_settings_request_wifi(&wifi) == ESP_ERR_INVALID_ARG);
  strcpy(wifi.ap.password,"12345678");
  wifi.ap.max_conn=9;
  assert(connection_settings_request_wifi(&wifi) == ESP_ERR_INVALID_ARG);
  wifi.ap.max_conn=4;
  allocation_failure=true;
  assert(connection_settings_request_wifi(&wifi) == ESP_ERR_NO_MEM && !saves);
  allocation_failure=false; task_failure=true;
  assert(connection_settings_request_wifi(&wifi) == ESP_ERR_NO_MEM && !saves);
  task_failure=false;
  assert(connection_settings_request_wifi(&wifi) == ESP_OK);
  assert(connection_settings_request_ble(&ble) == ESP_ERR_INVALID_STATE);
  assert(!g_config_wifi.enabled && !saves);
  wifi_error=ESP_FAIL;
  assert(finish().error == ESP_FAIL && !g_config_wifi.enabled && !saves);
  wifi_error=ESP_OK;
  assert(connection_settings_request_wifi(&wifi) == ESP_OK);
  assert(finish().error == ESP_OK && g_config_wifi.enabled && saves==1);
  wifi.enabled=false; save_error=ESP_FAIL;
  assert(connection_settings_request_wifi(&wifi) == ESP_OK);
  connection_settings_status_t status=finish();
  assert(status.error == ESP_FAIL && status.is_applied && !g_config_wifi.enabled);
  save_error=0;
  ble.max_conn=4;
  assert(connection_settings_request_ble(&ble) == ESP_ERR_INVALID_ARG);
  ble.max_conn=3; stop_error=ESP_FAIL;
  unsigned previous=saves;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_FAIL && starts==0 && saves==previous);
  stop_error=0; start_error=ESP_FAIL;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_FAIL && !g_config_ble.enabled && saves==previous);
  start_error=0; adv_error=ESP_FAIL;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_FAIL && saves==previous);
  adv_error=0;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_OK && g_config_ble.enabled && saves==previous+1);
  unsigned advertised=advertisements;
  ble.advertising=false;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_OK && advertisements==advertised);
  unsigned started=starts;
  ble.enabled=false;
  assert(connection_settings_request_ble(&ble) == ESP_OK);
  assert(finish().error == ESP_OK && starts==started && !g_config_ble.enabled);
  connection_settings_radio_state_t actual;
  hardware.bt_initialized=1;hardware.bt_running=0;
  assert(connection_settings_refresh_radios()==ESP_OK);
  connection_settings_get_radios(&actual);assert(actual.is_known && actual.ble_on && !actual.ble_ready);
  stuck_radio=true;previous=saves;
  assert(connection_settings_request_ble(&ble)==ESP_OK);
  assert(finish().error==ESP_ERR_INVALID_STATE && saves==previous);
  stuck_radio=false;hardware.bt_initialized=0;
  query_length=1;assert(connection_settings_refresh_radios()==ESP_ERR_INVALID_RESPONSE);
  connection_settings_get_radios(&actual);assert(!actual.is_known);
  query_length=sizeof(hardware);query_error=ESP_ERR_TIMEOUT;
  assert(connection_settings_refresh_radios()==ESP_ERR_TIMEOUT);
  connection_settings_get_radios(&actual);assert(!actual.is_known);
  query_error=0;assert(connection_settings_refresh_radios()==ESP_OK);
  now+=RADIO_FRESH_US;connection_settings_get_radios(&actual);assert(!actual.is_known);
  unsigned old_queries=queries, old_applies=wifi_applies;
  tos_config_wifi_t old_wifi=g_config_wifi;
  strcpy(wifi.ap.ssid,"Next hotspot");
  save_error=ESP_FAIL;
  assert(connection_settings_store_wifi(&wifi)==ESP_OK);
  assert(connection_settings_request_wifi(&wifi)==ESP_ERR_INVALID_STATE);
  status=finish();
  assert(status.error==ESP_FAIL && !status.is_applied);
  assert(memcmp(&g_config_wifi,&old_wifi,sizeof(old_wifi))==0);
  assert(queries==old_queries && wifi_applies==old_applies);
  save_error=ESP_OK;
  assert(connection_settings_store_wifi(&wifi)==ESP_OK);
  status=finish();
  assert(status.error==ESP_OK && !status.is_applied);
  assert(strcmp(g_config_wifi.ap.ssid,"Next hotspot")==0);
  assert(queries==old_queries && wifi_applies==old_applies);
  tos_config_ble_t old_ble=g_config_ble;
  strcpy(ble.name,"Next Bluetooth");ble.advertising=!old_ble.advertising;
  old_queries=queries;save_error=ESP_FAIL;
  assert(connection_settings_store_ble(&ble)==ESP_OK);
  assert(connection_settings_request_ble(&ble)==ESP_ERR_INVALID_STATE);
  status=finish();assert(status.error==ESP_FAIL&&!status.is_applied);
  assert(memcmp(&g_config_ble,&old_ble,sizeof(old_ble))==0&&queries==old_queries);
  save_error=ESP_OK;
  assert(connection_settings_store_ble(&ble)==ESP_OK);
  status=finish();assert(status.error==ESP_OK&&!status.is_applied);
  assert(strcmp(g_config_ble.name,"Next Bluetooth")==0);
  assert(g_config_ble.advertising==ble.advertising&&queries==old_queries);
  unsigned saved_before_region=saves, applied_before_region=wifi_applies;
  wifi_region_state_t region;
  assert(connection_settings_get_region(NULL)==ESP_ERR_INVALID_ARG);
  assert(connection_settings_request_region(NULL)==ESP_ERR_INVALID_ARG);
  assert(connection_settings_request_region("ZZ")==ESP_ERR_INVALID_ARG);
  assert(connection_settings_refresh_region()==ESP_OK);
  assert(connection_settings_get_region(&region)==ESP_OK && !strcmp(region.code,"BR"));
  now+=RADIO_FRESH_US;assert(connection_settings_get_region(&region)==ESP_ERR_TIMEOUT);
  assert(!region.code[0]);
  region_error=ESP_FAIL;assert(connection_settings_refresh_region()==ESP_FAIL);
  assert(connection_settings_get_region(&region)==ESP_FAIL);
  region_error=0;allocation_failure=true;
  assert(connection_settings_request_region("US")==ESP_ERR_NO_MEM);allocation_failure=false;
  task_failure=true;assert(connection_settings_request_region("US")==ESP_ERR_NO_MEM);task_failure=false;
  char requested_region[]="US";assert(connection_settings_request_region(requested_region)==ESP_OK);
  requested_region[0]='J';assert(connection_settings_request_wifi(&wifi)==ESP_ERR_INVALID_STATE);
  assert(connection_settings_request_region("JP")==ESP_ERR_INVALID_STATE);
  status=finish();assert(status.kind==CONNECTION_SETTINGS_REGION && status.is_applied && !status.error);
  assert(!strcmp(hardware_region.code,"US") && !hardware_region.is_auto);
  assert(connection_settings_get_region(&region)==ESP_OK && !strcmp(region.code,"US"));
  assert(saves==saved_before_region && wifi_applies==applied_before_region);
  region_error=ESP_FAIL;assert(connection_settings_request_region("BR")==ESP_OK);
  status=finish();assert(status.error==ESP_FAIL && !status.is_applied);
  assert(!strcmp(hardware_region.code,"US") && saves==saved_before_region);
  region_error=0;assert(connection_settings_refresh_region()==ESP_OK);
  assert(connection_settings_request_region("BR")==ESP_OK);status=finish();assert(status.is_applied);
  region_interleave=true;assert(connection_settings_refresh_region()==ESP_ERR_INVALID_STATE);
  assert(connection_settings_get_region(&region)!=ESP_OK);
  status=finish();assert(status.is_applied);assert(connection_settings_get_region(&region)==ESP_OK);
  puts("PASS: region cache interleaving and persistence, settings validation, PSRAM/task failures, overlap, radio failures, save failure, visibility and on/off persistence");
}
