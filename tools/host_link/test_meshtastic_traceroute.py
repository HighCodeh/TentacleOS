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

"""Exercise production traceroute parsing with truncated and overflowing protobufs."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/LoRa/meshtastic/mt_mod_traceroute.c').read_text()
adapter=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
adapter=adapter[adapter.index('static uint8_t handle_trace('):adapter.index('static uint8_t handle_alerts(')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>
#define MT_TRACE_MAX_HOPS 8
#define MT_PORT_TRACEROUTE 70
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
static bool locked;
#define portENTER_CRITICAL(lock) do{(void)(lock);assert(!locked);locked=true;}while(0)
#define portEXIT_CRITICAL(lock) do{(void)(lock);assert(locked);locked=false;}while(0)
#define ESP_LOGW ESP_LOGI
#define esp_err_to_name(error) "mock"
typedef struct {bool is_pending,is_ready;uint32_t target;uint8_t count;uint32_t hops[MT_TRACE_MAX_HOPS];} mt_mod_traceroute_snapshot_t;
#define ESP_LOGI(tag,...) do{(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
typedef struct {uint32_t from,to,id,request_id;uint8_t channel;bool want_response;} mt_packet_meta_t;
#define SPI_ID_LORACHAT_TRACE_START 0x1D
#define SPI_ID_LORACHAT_TRACE_CANCEL 0x1F
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_OK 0
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define LORA_TRACE_BYTES 40
#define LORA_TRACE_HEADER_BYTES 8
#define LORA_TRACE_VERSION 1
#define LORA_PROTO_MESHTASTIC 1
static atomic_bool s_chat_active,s_owns_radio;
static char s_trace_owner;
static int s_owned_proto,active_protocol;
static int lora_session_active(void){return active_protocol;}
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void put_u32(uint8_t *out,uint32_t value){memcpy(out,&value,4);}
static int sends,send_error;
static uint32_t last_packet;
typedef bool (*meshtastic_mesh_packet_cb_t)(uint32_t,void *);
static int meshtastic_mesh_send_data(uint32_t to,uint8_t channel,uint8_t hops,int port,const uint8_t *data,uint16_t length,uint32_t id,bool ack,bool response){
 (void)to;(void)channel;(void)hops;(void)port;(void)data;(void)length;(void)id;(void)ack;(void)response;assert(!locked);sends++;return send_error;
}
static int meshtastic_mesh_send_data_tracked(uint32_t to,uint8_t channel,uint8_t hops,int port,const uint8_t *data,uint16_t length,uint32_t id,bool ack,bool response,meshtastic_mesh_packet_cb_t callback,void *context){
 assert(!locked);if(!callback(++last_packet,context))return ESP_ERR_INVALID_STATE;
 return meshtastic_mesh_send_data(to,channel,hops,port,data,length,id,ack,response);
}
"""
checks=r"""
int main(void){
 uint32_t hops[MT_TRACE_MAX_HOPS];int count;
 const uint8_t valid[]={0x0A,8,1,0,0,0,2,0,0,0,0x0D,3,0,0,0};
 assert(decode_route(valid,sizeof(valid),hops,&count)&&count==3&&hops[0]==1&&hops[2]==3);
 assert(decode_route(NULL,0,hops,&count)&&count==0);
 assert(!decode_route(NULL,1,hops,&count));
 const uint8_t overflow[]={0x0A,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,2};
 assert(!decode_route(overflow,sizeof(overflow),hops,&count));
 const uint8_t unterminated[]={0x80,0x80};assert(!decode_route(unterminated,sizeof(unterminated),hops,&count));
 const uint8_t wrong_size[]={0x0A,3,1,2,3};assert(!decode_route(wrong_size,sizeof(wrong_size),hops,&count));
 const uint8_t unknown[]={0x11,1,2,3,4,5,6,7,8,0x12,1,9,0x10,42};assert(decode_route(unknown,sizeof(unknown),hops,&count)&&count==0);
 for(size_t i=1;i<sizeof(valid);i++){
  uint8_t *copy=__builtin_alloca(i);memcpy(copy,valid,i);
  bool ok=decode_route(copy,i,hops,&count);assert(ok==(i==10));
 }
 uint8_t many[2+4*(MT_TRACE_MAX_HOPS+1)]={0x0A,4*(MT_TRACE_MAX_HOPS+1)};
 assert(decode_route(many,sizeof(many),hops,&count)&&count==MT_TRACE_MAX_HOPS);
 const uint8_t huge[]={0x12,0xFF,0xFF,0xFF,0xFF,0x0F};assert(!decode_route(huge,sizeof(huge),hops,&count));
 const uint8_t zero[]={0};assert(!decode_route(zero,sizeof(zero),hops,&count));
 mt_mod_traceroute_init(7);mt_mod_traceroute_start(8);
 mt_packet_meta_t meta={.from=8,.to=7};
 mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));assert(mt_mod_traceroute_is_pending());
 meta.request_id=last_packet;
 mt_mod_traceroute_on_received(&meta,wrong_size,sizeof(wrong_size));assert(mt_mod_traceroute_is_pending());
 mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));assert(!mt_mod_traceroute_is_pending());
 uint32_t target;assert(mt_mod_traceroute_get_result(hops,&count,&target)&&target==8&&count==3);
 meta.want_response=true;int before=sends;mt_mod_traceroute_on_received(&meta,overflow,sizeof(overflow));assert(sends==before);
 mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));assert(sends==before+1);
 mt_mod_traceroute_cancel();
 static char owner,other;
 mt_mod_traceroute_snapshot_t snapshot;
 send_error=9;assert(mt_mod_traceroute_start_owned(8,&owner)==9);
 assert(mt_mod_traceroute_snapshot(&owner,&snapshot)==ESP_ERR_INVALID_STATE);
 send_error=0;assert(mt_mod_traceroute_start_owned(8,&owner)==0);
 assert(mt_mod_traceroute_start_owned(8,&other)==ESP_ERR_INVALID_STATE);
 assert(mt_mod_traceroute_cancel_owned(&other)==ESP_ERR_INVALID_STATE);
 assert(mt_mod_traceroute_snapshot(&owner,&snapshot)==0&&snapshot.is_pending&&snapshot.target==8);
 assert(!mt_mod_traceroute_is_pending());
 mt_mod_traceroute_cancel();assert(mt_mod_traceroute_snapshot(&owner,&snapshot)==0&&snapshot.is_pending);
 assert(mt_mod_traceroute_cancel_owned(&owner)==0);
 meta.want_response=false;mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));
 assert(mt_mod_traceroute_snapshot(&owner,&snapshot)==ESP_ERR_INVALID_STATE);
 assert(mt_mod_traceroute_start_owned(7,&owner)==ESP_ERR_INVALID_STATE);
 assert(mt_mod_traceroute_start_owned(UINT32_MAX,&owner)==ESP_ERR_INVALID_ARG);
 assert(mt_mod_traceroute_start_owned(8,&owner)==0);mt_mod_traceroute_init(7);
 assert(mt_mod_traceroute_snapshot(&owner,&snapshot)==ESP_ERR_INVALID_STATE);
 uint8_t request[4]={8},wire[41];uint16_t wire_length=0;
 memset(wire,0xAA,sizeof(wire));
 assert(handle_trace(0x1D,request,4,wire,sizeof(wire),&wire_length)==SPI_STATUS_BUSY);
 s_chat_active=true;s_owns_radio=true;s_owned_proto=1;active_protocol=1;
 assert(handle_trace(0x1D,request,3,wire,sizeof(wire),&wire_length)==SPI_STATUS_INVALID_ARG);
 assert(handle_trace(0x1D,request,4,wire,39,&wire_length)==SPI_STATUS_INVALID_ARG);
 assert(handle_trace(0x1D,request,4,wire,sizeof(wire),&wire_length)==0&&wire_length==40&&wire[0]==1&&wire[1]==1&&wire[4]==8&&wire[40]==0xAA);
 meta.want_response=false;mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));
 assert(handle_trace(0x1E,NULL,0,wire,sizeof(wire),&wire_length)==0&&wire[1]==1&&wire[2]==0);
 meta.request_id=last_packet;mt_mod_traceroute_on_received(&meta,valid,sizeof(valid));
 assert(handle_trace(0x1E,NULL,0,wire,sizeof(wire),&wire_length)==0&&wire[1]==0&&wire[2]==1&&wire[3]==3&&wire[8]==1&&wire[16]==3);
 assert(handle_trace(0x1F,NULL,0,wire,sizeof(wire),&wire_length)==0);
 assert(handle_trace(0x1E,NULL,0,wire,sizeof(wire),&wire_length)==SPI_STATUS_BUSY);
 uint32_t random=1;uint8_t input[64];
 for(int trial=0;trial<10000;trial++){
  for(size_t i=0;i<sizeof(input);i++){random=random*1664525u+1013904223u;input[i]=(uint8_t)(random>>24);}
  decode_route(input,trial%sizeof(input),hops,&count);
 }
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(source.split('#include')[0]+fixture+source[source.index('static const char *TAG'):]+adapter+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Meshtastic traceroute malformed-packet checks passed.')
