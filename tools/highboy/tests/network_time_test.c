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
#include <string.h>

#include "esp_netif_sntp.h"
#include PRODUCTION_SOURCE

static bool connected;
static unsigned inits, starts, stops;
static esp_err_t init_error, start_error;
static int64_t now_us;
static void (*callback)(struct timeval *);

const char *esp_err_to_name(esp_err_t error) {(void)error; return "fixture";}
int64_t esp_timer_get_time(void) {return now_us;}
bool wifi_service_is_connected(void) {return connected;}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *config) {
  ++inits;
  assert(!config->start && !config->wait_for_sync && config->sync_cb);
  assert(!strcmp(config->servers[0], TIME_REGIONS[s_region].server));
  callback = config->sync_cb;
  return init_error;
}
esp_err_t esp_netif_sntp_start(void) {++starts; return start_error;}
void esp_netif_sntp_deinit(void) {
  ++stops;
  struct timeval late = {.tv_sec=1900000000};
  callback(&late);
  assert(!s_has_sample);
}
static uint8_t reply[NETWORK_TIME_STATUS_SIZE];
static void request(bool enabled, uint8_t region, bool fresh) {
  uint8_t bytes[]={1,enabled,region,fresh}; uint8_t length=0;
  assert(network_time_handle(SPI_ID_TIME_NTP_CONFIG,bytes,sizeof(bytes),reply,&length)==SPI_STATUS_OK);
  assert(length==sizeof(reply)&&reply[0]==1&&reply[1]==enabled&&reply[2]==region);
}
int main(void) {
  request(true,1,false); assert(!inits&&!reply[3]&&!reply[5]);
  connected=true; request(true,1,false); assert(inits==1&&starts==1&&reply[4]&&!reply[5]);
  request(true,1,false); assert(inits==1&&starts==1);
  struct timeval sample={.tv_sec=1900000000}; callback(&sample);
  now_us=3000000; request(true,1,false);
  uint64_t epoch=0;memcpy(&epoch,reply+8,sizeof(epoch));assert(reply[5]&&epoch==1900000003);
  struct timeval invalid={.tv_sec=1};callback(&invalid);assert(s_epoch==sample.tv_sec);
  request(true,3,false);assert(inits==2&&stops==1&&!reply[5]);
  request(true,3,true);assert(inits==3&&stops==2&&!reply[5]);
  connected=false;request(true,3,false);assert(stops==3&&!s_is_active);
  callback(&sample);assert(!s_has_sample);
  connected=true;init_error=ESP_ERR_NO_MEM;request(true,3,false);assert(!s_is_active&&!s_is_accepting);
  init_error=ESP_OK;start_error=ESP_FAIL;request(true,3,false);assert(!s_is_active&&!s_is_accepting&&stops==4);
  start_error=ESP_OK;request(true,3,false);assert(s_is_active);
  request(false,3,false);assert(!s_is_active&&!s_has_sample&&!s_is_accepting);
  request(false,3,false);unsigned before=inits;
  for(unsigned region=0;region<TIME_REGION_COUNT;region++){request(true,region,false);assert(s_is_active);}
  assert(inits==before+TIME_REGION_COUNT);
  uint8_t length=99;uint8_t bad[]={1,1,TIME_REGION_COUNT,0};
  assert(network_time_handle(SPI_ID_TIME_NTP_CONFIG,bad,sizeof(bad),reply,&length)==SPI_STATUS_INVALID_ARG&&length==0);
  assert(network_time_handle(SPI_ID_TIME_NTP_STATUS,bad,1,reply,&length)==SPI_STATUS_UNSUPPORTED);
  assert(network_time_handle(SPI_ID_TIME_NTP_CONFIG,NULL,4,reply,&length)==SPI_STATUS_INVALID_ARG);
  puts("PASS: actual C5 SDK SNTP lifecycle, regional servers, no-radio startup, bounded snapshots, malformed input, late callbacks and init/start cleanup failures");
}
