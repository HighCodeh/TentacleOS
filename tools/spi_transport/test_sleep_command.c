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
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "spi_protocol.h"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NO_MEM 3
#define ESP_ERR_TIMEOUT 4
#define ESP_ERR_INVALID_RESPONSE 5
#define ESP_ERR_INVALID_CRC 6
#define ESP_ERR_NOT_SUPPORTED 7
#define ESP_ERR_NOT_FOUND 8
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define atomic_load(x) (*(x))
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;
typedef enum {SPI_BRIDGE_PHASE_LOCAL,SPI_BRIDGE_PHASE_LOCK,SPI_BRIDGE_PHASE_SEND,
 SPI_BRIDGE_PHASE_RECEIVE,SPI_BRIDGE_PHASE_VALIDATE,SPI_BRIDGE_PHASE_PEER} spi_bridge_phase_t;
static void *s_spi_mutex=(void *)1,*s_recovery_owner;
static bool s_suspended,s_bridge_alive=true,s_is_command_in_flight,s_transport_ready=true,s_peer_may_sleep;
static int held,takes,gives,stage,sends;
static bool lock_fails;
static spi_status_t peer_status;
static int64_t esp_timer_get_time(void){return 100;}
static void *xTaskGetCurrentTaskHandle(void){return (void *)2;}
static bool recovery_allows_command(spi_id_t id){(void)id;return true;}
static void *xSemaphoreCreateMutex(void){return (void *)1;}
static int xSemaphoreTake(void *m,unsigned ticks){assert(m && ticks && !held);takes++;if(lock_fails)return 0;held=1;return pdTRUE;}
static void xSemaphoreGive(void *m){assert(m && held);held=0;gives++;}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static int retain_failure(spi_id_t id,spi_bridge_phase_t p,int64_t start,int result){(void)id;(void)p;(void)start;return result;}
uint16_t esp_rom_crc16_le(uint16_t crc,const uint8_t *bytes,uint32_t length) {
 crc=(uint16_t)~crc;
 for(uint32_t i=0;i<length;i++){crc^=bytes[i];for(unsigned b=0;b<8;b++)crc=(uint16_t)((crc>>1)^((crc&1)?0x8408:0));}
 return (uint16_t)~crc;
}
static int transport_send(const uint8_t *tx,int64_t deadline){
 sends++;assert(held && deadline>100);const spi_header_t *h=(const spi_header_t *)tx;
 assert(spi_header_cmd(h)==SPI_ID_SYSTEM_POWER_STATE && h->length==2);
 assert(tx[sizeof(*h)]==SPI_POWER_DEEP && tx[sizeof(*h)+1]==SPI_POWER_REVISION);
 return stage==1?ESP_ERR_TIMEOUT:ESP_OK;
}
static int recv_frame(uint8_t *tx,uint8_t *rx,size_t size,spi_id_t id,bool response,int64_t deadline){
 assert(held && size==SPI_FRAME_SIZE && response && deadline>100);(void)tx;
 if(stage==2)return ESP_ERR_TIMEOUT;
 memset(rx,0,size);spi_header_t *h=(spi_header_t *)rx;
 *h=(spi_header_t){.sync=SPI_SYNC_BYTE,.type=SPI_TYPE_RESP,.category=SPI_CMD_CAT(id),.op=SPI_CMD_OP(id),.length=1};
 rx[sizeof(*h)]=peer_status;spi_frame_seal(h,1);
 if(stage==3)h->sync=0;
 if(stage==4)rx[sizeof(*h)]^=1;
 return ESP_OK;
}
/* PRODUCTION */
int main(void){
 const uint8_t request[]={SPI_POWER_DEEP,SPI_POWER_REVISION};
 for(stage=0;stage<=4;stage++){
  peer_status=SPI_STATUS_OK;held=1;takes=gives=0;
  assert(spi_bridge_request_deep_sleep_locked(1000)==(stage==0?ESP_OK:stage<3?ESP_ERR_TIMEOUT:stage==3?ESP_ERR_INVALID_RESPONSE:ESP_ERR_INVALID_CRC));
  assert(held && takes==0 && gives==0 && !s_is_command_in_flight);
  held=0;
  (void)spi_bridge_send_command(SPI_ID_SYSTEM_POWER_STATE,request,2,NULL,NULL,0,1000);
  assert(!held && takes==1 && gives==1 && !s_is_command_in_flight);
 }
 spi_bridge_phase_t phase=SPI_BRIDGE_PHASE_PEER;
 stage=0;held=0;sends=0;lock_fails=true;
 assert(spi_bridge_send_command_with_phase(SPI_ID_SYSTEM_POWER_STATE,request,2,NULL,NULL,0,1000,&phase)==ESP_ERR_TIMEOUT);
 assert(phase==SPI_BRIDGE_PHASE_LOCK && sends==0 && !held);
 lock_fails=false;
 for(stage=0;stage<=4;stage++) {
  phase=SPI_BRIDGE_PHASE_LOCAL;
  (void)spi_bridge_send_command_with_phase(SPI_ID_SYSTEM_POWER_STATE,request,2,NULL,NULL,0,1000,&phase);
  assert(phase==(stage==0?SPI_BRIDGE_PHASE_PEER:stage==1?SPI_BRIDGE_PHASE_SEND:stage==2?SPI_BRIDGE_PHASE_RECEIVE:SPI_BRIDGE_PHASE_VALIDATE));
  assert(!held);
 }
 assert(sends==5);
 phase=SPI_BRIDGE_PHASE_PEER;
 assert(spi_bridge_send_command_with_phase(SPI_ID_SYSTEM_POWER_STATE,NULL,2,NULL,NULL,0,1000,&phase)==ESP_ERR_INVALID_ARG && phase==SPI_BRIDGE_PHASE_LOCAL);
 stage=0;held=1;peer_status=SPI_STATUS_BUSY;takes=gives=0;
 assert(spi_bridge_request_deep_sleep_locked(1000)==ESP_ERR_INVALID_STATE && held && !takes && !gives);
 peer_status=SPI_STATUS_UNSUPPORTED;
 assert(spi_bridge_request_deep_sleep_locked(1000)==ESP_ERR_NOT_SUPPORTED && held);
 s_suspended=true;
 assert(spi_bridge_request_deep_sleep_locked(1000)==ESP_ERR_INVALID_STATE && held);
 puts("PASS: locked deep-sleep request retains ownership on success, peer rejection and transport failure; normal commands unlock");
}
