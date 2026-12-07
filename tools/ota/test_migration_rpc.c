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
#include "ota_migration.h"
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_ID_SYSTEM_MIGRATION_INFO 1
#define SPI_ID_SYSTEM_FLASH_READ 2
#define SPI_ID_SYSTEM_MIGRATION_BEGIN 3
#define SPI_ID_SYSTEM_MIGRATION_DATA 4
#define SPI_ID_SYSTEM_MIGRATION_STATUS 5
#define SPI_ID_SYSTEM_MIGRATION_COMMIT 6
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(tag,...) do {(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
#define ESP_LOGI(tag,...) ((void)(tag))
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_MAIN 0
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define SPI_OTA_STATE_ERASING 1
#define SPI_OTA_STATE_READY 2
#define SPI_OTA_STATE_RECEIVING 3
typedef int portMUX_TYPE;
typedef int spi_id_t;
typedef struct {int state;} spi_ota_status_t;
/* WIRE */
/* DECLARATIONS */
static unsigned scenario,allocations,written,reboots;
static int64_t clock_us;
static void (*task)(void *);
static bool http_busy;
static void ota_service_get_status(spi_ota_status_t *out) {out->state=0;}
static bool ota_http_is_active(void) {return http_busy;}
bool ota_migration_available(void) {return true;}
esp_err_t ota_migration_recovery_state(ota_recovery_state_t *out) {*out=OTA_RECOVERY_IDLE;return ESP_OK;}
static const char *esp_err_to_name(int err) {(void)err;return "fixture";}
static int64_t esp_timer_get_time(void) {return clock_us;}
static esp_err_t esp_flash_get_size(void *chip,uint32_t *out) {(void)chip;*out=0x800000;return ESP_OK;}
static esp_err_t esp_flash_read(void *chip,void *out,uint32_t at,size_t n) {(void)chip;for(size_t i=0;i<n;i++)((uint8_t*)out)[i]=(at+i)&255;return ESP_OK;}
static void *heap_caps_malloc(size_t n,int caps) {assert(n==OTA_MIGRATION_TABLE_SIZE+OTA_RECOVERY_SECTOR&&caps==3);if(scenario==1)return NULL;allocations++;return malloc(n);}
static void tracked_free(void *p) {if(p)allocations--;free(p);}
#define free tracked_free
static void vTaskDelete(void *p) {(void)p;}
static void esp_restart(void) {reboots++;}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int stack,void *arg,int prio,void *out,int core) {
 (void)name;(void)arg;(void)out;assert(stack==MIGRATION_RPC_STACK&&prio==4&&core==0);
 if(scenario==2)return 0;task=fn;return pdPASS;
}
esp_err_t ota_migration_begin(const ota_migration_plan_t *plan) {assert(plan->image_size==10003);return scenario==3?ESP_FAIL:ESP_OK;}
esp_err_t ota_migration_write(uint32_t offset,const void *data,size_t n) {
 assert(offset==written);for(size_t i=0;i<n;i++)assert(((const uint8_t*)data)[i]==((offset+i)&255));
 if(scenario==4)return ESP_FAIL;written+=n;return ESP_OK;
}
esp_err_t ota_migration_finish(void) {assert(written==10003);return scenario==5?ESP_FAIL:ESP_OK;}
uint8_t ota_migration_rpc_dispatch(spi_id_t,const uint8_t*,uint8_t,uint8_t*,uint8_t*);
static void vTaskDelay(unsigned ticks) {
 clock_us+=(int64_t)ticks*1000;
 if(scenario==6){clock_us+=MIGRATION_RPC_STALL_US;return;}
 if(!s_is_active||s_status.state!=SPI_MIGRATION_STATE_IMAGE)return;
 uint8_t out[255],length;
 if(s_status.written==10003) {
   spi_http_read_t req={.token=42};
   assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_COMMIT,(uint8_t*)&req,sizeof(req),out,&length)==SPI_STATUS_OK);
   return;
 }
 while(s_status.state==SPI_MIGRATION_STATE_IMAGE&&s_status.received<10003) {
   spi_migration_data_t chunk={.token=42,.offset=s_status.received,.phase=SPI_MIGRATION_IMAGE};
   unsigned n=10003-chunk.offset;if(n>224)n=224;
   if(n>4096-s_block_size)n=4096-s_block_size;chunk.length=n;
   for(unsigned i=0;i<n;i++)chunk.data[i]=(chunk.offset+i)&255;
   assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_DATA,(uint8_t*)&chunk,sizeof(chunk),out,&length)==SPI_STATUS_OK);
   assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_DATA,(uint8_t*)&chunk,sizeof(chunk),out,&length)==SPI_STATUS_OK);
 }
}
/* FUNCTIONS */
int main(void) {
 for(scenario=0;scenario<7;scenario++) {
   memset(&s_status,0,sizeof(s_status));s_is_active=false;clock_us=0;written=reboots=0;task=NULL;
   uint8_t out[255],length;
   spi_migration_begin_t begin={.token=42,.size=10003};
   http_busy=true;
   assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_BEGIN,(uint8_t*)&begin,sizeof(begin),out,&length)==SPI_STATUS_BUSY);http_busy=false;
   int status=ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_BEGIN,(uint8_t*)&begin,sizeof(begin),out,&length);
   if(scenario==1||scenario==2){assert(status==SPI_STATUS_ERROR&&allocations==0);continue;}
   assert(status==SPI_STATUS_OK&&task);
   assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_BEGIN,(uint8_t*)&begin,sizeof(begin),out,&length)==SPI_STATUS_OK);
   begin.token++;assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_BEGIN,(uint8_t*)&begin,sizeof(begin),out,&length)==SPI_STATUS_BUSY);
   spi_migration_data_t chunk={.token=42,.phase=SPI_MIGRATION_TABLE};
   while(chunk.offset<3072){chunk.length=3072-chunk.offset<224?3072-chunk.offset:224;
     assert(ota_migration_rpc_dispatch(SPI_ID_SYSTEM_MIGRATION_DATA,(uint8_t*)&chunk,sizeof(chunk),out,&length)==SPI_STATUS_OK);chunk.offset+=chunk.length;}
   task(NULL);assert(allocations==0);
   assert(s_status.state==(scenario==0?SPI_MIGRATION_STATE_DONE:SPI_MIGRATION_STATE_ERROR));
   assert(reboots==(scenario==0?1U:0U));
 }
 puts("PASS: migration RPC retries, chunk boundaries, PSRAM/task failures, writer errors, timeout and commit");
}
