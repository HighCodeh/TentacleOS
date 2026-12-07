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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NO_MEM 0x101
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_ID_SYSTEM_HTTP_BEGIN 1
#define SPI_ID_SYSTEM_HTTP_READ 2
#define SPI_ID_SYSTEM_HTTP_CLOSE 3
#define SPI_ID_SYSTEM_UPDATE_INFO 4
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) do { (void)(tag); if (0) printf(__VA_ARGS__); } while (0)
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_MAIN 0
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
typedef int portMUX_TYPE;
typedef int esp_err_t;
typedef int spi_id_t;
#define SPI_OTA_STATE_ERASING 1
#define SPI_OTA_STATE_READY 2
#define SPI_OTA_STATE_RECEIVING 3
typedef struct {int state;} spi_ota_status_t;
static void ota_service_get_status(spi_ota_status_t *out) {out->state=0;}
/* WIRE */
/* DECLARATIONS */
static unsigned scenario,allocations,total,read_count,consumed;
static int64_t clock_us;
static void (*task)(void *);
static const char *esp_err_to_name(int error) {(void)error;return "fixture";}
static int64_t esp_timer_get_time(void) {return clock_us;}
static void *heap_caps_malloc(size_t n,int caps) {
  assert(n==HTTP_BUFFER_SIZE&&caps==3);if(scenario==4)return NULL;allocations++;return malloc(n);
}
static void checked_free(void *p) {if(p)allocations--;free(p);}
#define free checked_free
static void vTaskDelete(void *p) {(void)p;}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int stack,void *arg,int priority,void *out,int core) {
  (void)name;(void)arg;(void)out;assert(stack==HTTP_TASK_STACK&&priority==4&&core==0);
  if(scenario==5)return 0;task=fn;return pdPASS;
}
static int esp_crt_bundle_attach(void *p) {(void)p;return 0;}
typedef struct {const char *url;int timeout_ms;bool disable_auto_redirect;int (*crt_bundle_attach)(void *);int buffer_size;} esp_http_client_config_t;
typedef void *esp_http_client_handle_t;
static esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config) {
  assert(config->disable_auto_redirect&&config->crt_bundle_attach==esp_crt_bundle_attach);
  assert(config->timeout_ms==5000);return (void *)1;
}
static esp_err_t esp_http_client_open(void *client,int length) {(void)client;assert(length==0);return scenario==1?ESP_FAIL:ESP_OK;}
static int64_t esp_http_client_fetch_headers(void *c) {(void)c;return scenario==2?HTTP_MAX_BYTES+1:total;}
static int esp_http_client_get_status_code(void *c) {(void)c;return scenario==8?302:200;}
static int esp_http_client_read(void *c,char *out,int cap) {
  (void)c;if(scenario==3)return -1;unsigned count=total-read_count;
  if(count>(unsigned)cap)count=cap;
  for(unsigned i=0;i<count;i++)out[i]=(uint8_t)(read_count+i);
  read_count+=count;return count;
}
static void esp_http_client_cleanup(void *c) {assert(c);}
static uint8_t update_info(uint8_t *out,uint8_t *length) {(void)out;*length=0;return SPI_STATUS_OK;}
uint8_t ota_http_dispatch(spi_id_t,const uint8_t *,uint8_t,uint8_t *,uint8_t *);
static void vTaskDelay(unsigned ticks) {
  clock_us+=(int64_t)ticks*1000;
  if(scenario==7) {clock_us+=HTTP_IDLE_US;return;}
  spi_http_read_t read={.token=s_request.token,.offset=consumed};
  spi_http_reply_t reply={0},duplicate={0};uint8_t length=0;
  assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_READ,(uint8_t *)&read,sizeof(read),(uint8_t *)&reply,&length)==SPI_STATUS_OK);
  assert(length==sizeof(reply)&&reply.offset==consumed);
  assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_READ,(uint8_t *)&read,sizeof(read),(uint8_t *)&duplicate,&length)==SPI_STATUS_OK);
  assert(!memcmp(&reply,&duplicate,sizeof(reply)));
  for(unsigned i=0;i<reply.length;i++)assert(reply.data[i]==(uint8_t)(consumed+i));
  consumed+=reply.length;
  if(reply.error||reply.flags&SPI_HTTP_FLAG_DONE||scenario==6)
    assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_CLOSE,(uint8_t *)&read,sizeof(read),(uint8_t *)&duplicate,&length)==SPI_STATUS_OK);
}
static bool ota_migration_rpc_is_active(void) { return false; }

/* FUNCTIONS */
int main(void) {
  for(scenario=0;scenario<9;scenario++) {
    clock_us=consumed=read_count=0;total=10003;task=NULL;
    spi_http_begin_t begin={.token=42,.limit=20000,.url="http://127.0.0.1/file"};
    uint8_t output[255],length;
    assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_BEGIN,(uint8_t *)&begin,sizeof(begin)-1,output,&length)==SPI_STATUS_INVALID_ARG);
    uint8_t status=ota_http_dispatch(SPI_ID_SYSTEM_HTTP_BEGIN,(uint8_t *)&begin,sizeof(begin),output,&length);
    if(scenario==5) {assert(status==SPI_STATUS_ERROR&&!ota_http_is_active());continue;}
    assert(status==SPI_STATUS_OK&&task&&ota_http_is_active());
    assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_BEGIN,(uint8_t *)&begin,sizeof(begin),output,&length)==SPI_STATUS_OK);
    begin.token++;assert(ota_http_dispatch(SPI_ID_SYSTEM_HTTP_BEGIN,(uint8_t *)&begin,sizeof(begin),output,&length)==SPI_STATUS_BUSY);
    task(NULL);assert(!ota_http_is_active()&&allocations==0);
    if(scenario==0)assert(consumed==total);
    else assert(consumed<total);
  }
  puts("PASS: C5 bounded streaming, duplicate reads, HTTP failures, redirects, cancellation, task/PSRAM failure and idle expiry");
}
