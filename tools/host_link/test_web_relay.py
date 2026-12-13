#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Exercise production P4 WebUI credit flow and contiguous SPI ingress."""
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_web.c').read_text()
def function(name):
 start=source.rindex('static '+name)
 return source[start:source.index('\n}',start)+2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_RESPONSE 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_TIMEOUT 3
#define SPI_MAX_PAYLOAD 255
#define SPI_HOST_WEB_FRAME_MAX 4096
#define SPI_HOST_WEB_CHUNK_MAX 247
#define WEB_RX_INPUT_MAX 512
#define WEB_RX_BURST 16
#define WEB_SPI_TIMEOUT_MS 1000
#define WEB_CREDIT_WAIT_US 3000000LL
#define WEB_US_PER_MS 1000
#define WEB_CREDIT_POLL_MS 10
#define SPI_ID_HOST_WEB_STATUS 1
#define SPI_ID_HOST_WEB_TX 2
#define SPI_ID_HOST_WEB_RX 3
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define pdMS_TO_TICKS(ms) (ms)
typedef struct {uint32_t session;uint16_t offset,total;} spi_host_web_chunk_t;
typedef struct {uint32_t session;uint8_t authenticated;} spi_host_web_poll_t;
typedef struct {uint32_t session;uint8_t running,connected,authenticated,tx_credits;char address[16];} spi_host_web_status_t;
#define SPI_TYPE_RESP 2
typedef struct {uint8_t length,type;uint16_t command;} spi_header_t;
static uint16_t spi_header_cmd(const spi_header_t *header){return header->command;}
typedef enum {SPI_BRIDGE_PHASE_LOCAL,SPI_BRIDGE_PHASE_LOCK,SPI_BRIDGE_PHASE_SEND,
 SPI_BRIDGE_PHASE_RECEIVE,SPI_BRIDGE_PHASE_VALIDATE,SPI_BRIDGE_PHASE_PEER} spi_bridge_phase_t;
static int s_lock,mode,polls,transmits,feeds,rx_index,attempts;
static bool cancelled_generation;

static uint32_t s_session=1,s_rx_session;
static uint16_t s_rx_offset,s_rx_total;
static atomic_bool s_want_active=true,s_io_failed;
static int64_t clock_us;
static size_t bytes;
static spi_host_web_chunk_t input[4];
static uint8_t input_size[4];
static unsigned input_count;
static void write_frame(uint32_t,const uint8_t*,size_t);
static unsigned failure_reports;
static const char *failure_stage;
static int failure_error;
static void report_io_failure(const char *stage, int error) {s_io_failed=true;failure_reports++;failure_stage=stage;failure_error=error;}
static bool host_link_generation_matches(void (*writer)(uint32_t,const uint8_t*,size_t),uint32_t generation) {(void)writer;return generation==7 && !cancelled_generation;}
static uint32_t host_link_session_generation(void (*writer)(uint32_t,const uint8_t*,size_t)) {(void)writer;return 7;}
static bool host_link_sec_is_authenticated(void) {return true;}
static bool host_link_feed(void (*writer)(uint32_t,const uint8_t*,size_t),uint32_t generation,const uint8_t *data,size_t length) {(void)writer;assert(generation==7 && data && length);feeds++;return true;}
static int64_t esp_timer_get_time(void) {return clock_us;}
static void vTaskDelay(unsigned ms) {clock_us+=(int64_t)ms*1000;}
static int spi_bridge_send_command(int op,const uint8_t *data,size_t length,spi_header_t *response,uint8_t *out,size_t cap,unsigned timeout) {
 (void)timeout;
 if(op==SPI_ID_HOST_WEB_STATUS){assert(length==sizeof(spi_host_web_poll_t) && cap==sizeof(spi_host_web_status_t));polls++;
 if((mode==3&&polls<=2)||mode==4){response->type=SPI_TYPE_RESP;response->command=op;response->length=0;return ESP_ERR_INVALID_STATE;}
 if(mode==5)return ESP_ERR_INVALID_STATE;
 spi_host_web_status_t state={.session=mode==2?2:1,.connected=1,.tx_credits=mode==1?0:(polls>2)};memcpy(out,&state,sizeof(state));response->length=sizeof(state);return 0;}
 if(op==SPI_ID_HOST_WEB_TX){spi_host_web_chunk_t h;memcpy(&h,data,sizeof(h));assert(h.session==1 && h.total==1000 && h.offset==bytes);bytes+=length-sizeof(h);transmits++;return 0;}
 assert(op==SPI_ID_HOST_WEB_RX && cap==255);
 if((unsigned)rx_index==input_count){response->length=0;return 0;}
 memcpy(out,&input[rx_index],sizeof(input[0]));memset(out+sizeof(input[0]),42,input_size[rx_index]);response->length=sizeof(input[0])+input_size[rx_index];rx_index++;return 0;
 }
static int spi_bridge_send_command_with_phase(int op,const uint8_t *data,size_t length,spi_header_t *response,uint8_t *out,size_t cap,unsigned timeout,spi_bridge_phase_t *phase) {
 attempts++;assert(timeout>0 && timeout<=WEB_SPI_TIMEOUT_MS);
 if(mode>=6 && mode<=12) {
  if((mode==6 && attempts<=2)||mode==7||mode==8||mode==9||mode==10||mode==11||(mode==12&&attempts==2)) {
   *phase=mode==9?SPI_BRIDGE_PHASE_RECEIVE:mode==10?SPI_BRIDGE_PHASE_SEND:SPI_BRIDGE_PHASE_LOCK;
   clock_us+=(int64_t)timeout*1000;
   if(mode==8)s_want_active=false;
   if(mode==11)cancelled_generation=true;
   return ESP_ERR_TIMEOUT;
  }
 }
 *phase=SPI_BRIDGE_PHASE_PEER;
 return spi_bridge_send_command(op,data,length,response,out,cap,timeout);
}
"""
test=r"""
int main(void) {
 uint8_t frame[1000]={0};write_frame(7,frame,sizeof(frame));assert(bytes==1000 && transmits==5 && polls==3 && !s_io_failed);
 mode=1;polls=transmits=0;write_frame(7,frame,sizeof(frame));assert(s_io_failed && transmits==0 && clock_us>=3000000);
 assert(failure_reports==1 && strcmp(failure_stage,"waiting for output credits")==0 && failure_error==ESP_ERR_TIMEOUT);
 mode=2;s_io_failed=false;write_frame(7,frame,sizeof(frame));assert(s_io_failed && transmits==0);
 assert(strcmp(failure_stage,"checking output credits")==0 && failure_error==ESP_ERR_INVALID_RESPONSE);
 mode=3;s_io_failed=false;polls=transmits=0;bytes=0;clock_us=0;
 write_frame(7,frame,sizeof(frame));assert(!s_io_failed&&polls==3&&transmits==5&&bytes==1000&&clock_us==20000);
 mode=4;s_io_failed=false;polls=transmits=0;bytes=0;clock_us=0;
 write_frame(7,frame,sizeof(frame));assert(s_io_failed&&transmits==0&&clock_us==3000000);
 mode=5;s_io_failed=false;polls=transmits=0;clock_us=0;
 write_frame(7,frame,sizeof(frame));assert(s_io_failed&&transmits==0&&polls==1&&clock_us==0);

 for(mode=6;mode<=12;mode++) {
  polls=transmits=attempts=0;bytes=0;clock_us=0;s_io_failed=false;s_want_active=true;cancelled_generation=false;
  write_frame(7,frame,sizeof(frame));
  if(mode==6)assert(!s_io_failed && transmits==5 && attempts==7 && bytes==1000);
  if(mode==7)assert(s_io_failed && transmits==0 && attempts==3 && clock_us==3000000);
  if(mode==8||mode==11)assert(!s_io_failed && transmits==0 && attempts==1);
  if(mode==9||mode==10)assert(s_io_failed && transmits==0 && attempts==1);
  if(mode==12)assert(!s_io_failed && transmits==5 && attempts==6 && bytes==1000);
 }
 cancelled_generation=false;
 s_want_active=false;s_io_failed=false;polls=0;write_frame(7,frame,sizeof(frame));assert(!polls && !s_io_failed);s_want_active=true;
 input[0]=(spi_host_web_chunk_t){1,0,300};input_size[0]=247;input[1]=(spi_host_web_chunk_t){1,247,300};input_size[1]=53;input_count=2;
 assert(receive_input(1)==ESP_OK && feeds==2 && s_rx_offset==0);
 rx_index=0;input_count=1;input[0]=(spi_host_web_chunk_t){1,1,300};assert(receive_input(1)==ESP_ERR_INVALID_RESPONSE);
 rx_index=0;input[0]=(spi_host_web_chunk_t){1,0,513};assert(receive_input(1)==ESP_ERR_INVALID_RESPONSE);
 rx_index=0;input[0]=(spi_host_web_chunk_t){1,0,300};assert(receive_input(1)==ESP_OK && s_rx_offset==247);
 rx_index=0;input[0]=(spi_host_web_chunk_t){2,0,10};input_size[0]=10;assert(receive_input(2)==ESP_OK && s_rx_offset==0);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);unit=path/'test.c';unit.write_text(source.split("#include")[0]+fixture+function('esp_err_t receive_input(')+function('void write_frame(')+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(unit),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('P4 WebUI credits, stalled reader, stale session and contiguous ingress passed')
