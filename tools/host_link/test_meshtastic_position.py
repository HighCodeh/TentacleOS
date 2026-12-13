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

"""Check fixed-position persistence and coherent runtime snapshots with mocked NVS."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/LoRa/meshtastic/mt_mod_position.c').read_text()
body=source[source.index('static const char *TAG'):]
adapter=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
wire=adapter[adapter.index('static uint8_t handle_position('):adapter.index('static uint8_t handle_telemetry(')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdatomic.h>
#include <stdio.h>
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NVS_NOT_FOUND 3
#define ESP_LOGI(tag,...) do{(void)(tag);if(0)printf(__VA_ARGS__);}while(0)
#define ESP_LOGW ESP_LOGI
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define MT_PORT_POSITION 3
#define LORA_POSITION_BYTES 13
#define LORA_POSITION_SCALE 10
#define LORA_LATITUDE_E7_LIMIT 900000000
#define LORA_LONGITUDE_E7_LIMIT 1800000000
#define SPI_ID_LORACFG_MC_POSITION_GET 0x2A
#define SPI_ID_LORACFG_MC_POSITION_SET 0x2B
#define LORA_PROTO_MESHCORE 2
typedef int lora_proto_t;
static int meshcore_set_advert_latlon(int32_t lat,int32_t lon,bool has){(void)lat;(void)lon;(void)has;return 0;}
static void meshcore_get_advert_latlon(int32_t *lat,int32_t *lon,bool *has){*lat=-23000000;*lon=44000000;*has=true;}
#define SPI_ID_LORACFG_POSITION_SET 0x29
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define SPI_STATUS_OK 0
#define LORA_PROTO_MESHTASTIC 1
static atomic_bool s_owns_radio, s_chat_active;
static int s_owned_proto, active_proto;
static int lora_session_active(void){return active_proto;}
static void led_signal_warning(void){}
static void led_signal_info(void){}
static void put_u32(uint8_t *out,uint32_t value){memcpy(out,&value,4);}
#define mt_role_current() 0
#define mt_role_should_respond(role) true
#define mt_role_position_interval_secs(role) 900
#define esp_err_to_name(error) "mock error"
typedef int esp_err_t;
typedef int portMUX_TYPE;
typedef struct {bool is_enabled;int32_t latitude_e7,longitude_e7,altitude_m;} mt_mod_position_snapshot_t;
typedef struct {bool want_response;uint32_t from,id;uint8_t channel;} mt_packet_meta_t;
static int read_length,write_error,erase_error,commit_error,writes,commits,sends;
static int32_t stored[3];
static int mt_nvs_get_blob(const char *key,void *out,size_t size){(void)key;assert(size==sizeof(stored));memcpy(out,stored,size);return read_length;}
static int mt_nvs_set_blob(const char *key,const void *data,size_t size){(void)key;writes++;if(!write_error){memcpy(stored,data,size);read_length=size;}return write_error;}
static int mt_nvs_erase(const char *key){(void)key;return erase_error;}
static int mt_nvs_commit(void){commits++;return commit_error;}
static void meshtastic_mesh_send_data(uint32_t to,uint8_t channel,uint8_t hops,uint8_t port,const uint8_t *data,uint16_t len,uint32_t reply,bool ack,bool encrypted){(void)to;(void)channel;(void)hops;(void)port;(void)data;(void)len;(void)reply;(void)ack;(void)encrypted;sends++;}
"""
checks=r"""
int main(void){
 mt_mod_position_snapshot_t value;
 assert(mt_mod_position_snapshot(NULL)==ESP_ERR_INVALID_ARG);
 assert(mt_mod_position_snapshot(&value)==ESP_ERR_INVALID_STATE);
 assert(mt_mod_position_set_fixed(0,0,0)==ESP_ERR_INVALID_STATE&&writes==0);
 mt_mod_position_init(1);assert(mt_mod_position_snapshot(&value)==0&&!value.is_enabled);
 assert(mt_mod_position_set_fixed(900000001,0,0)==ESP_ERR_INVALID_ARG);
 assert(mt_mod_position_set_fixed(0,-1800000001,0)==ESP_ERR_INVALID_ARG&&writes==0);
 assert(mt_mod_position_set_fixed(-900000000,1800000000,-100)==0);
 mt_mod_position_snapshot(&value);assert(value.is_enabled&&value.latitude_e7==-900000000&&value.altitude_m==-100);
 write_error=9;assert(mt_mod_position_set_fixed(0,0,0)==9);mt_mod_position_snapshot(&value);assert(value.latitude_e7==-900000000);
 erase_error=9;assert(mt_mod_position_remove_fixed()==9&&commits==0);
 erase_error=0;commit_error=9;assert(mt_mod_position_remove_fixed()==9);mt_mod_position_snapshot(&value);assert(value.is_enabled);
 commit_error=0;erase_error=ESP_ERR_NVS_NOT_FOUND;assert(mt_mod_position_remove_fixed()==0);mt_mod_position_snapshot(&value);assert(!value.is_enabled);
 write_error=0;assert(mt_mod_position_set_fixed(123,456,789)==0);mt_mod_position_init(1);mt_mod_position_snapshot(&value);assert(value.is_enabled&&value.longitude_e7==456);
 mt_mod_position_tick(900);assert(sends==1);mt_mod_position_tick(901);assert(sends==1);
 read_length=0;mt_mod_position_init(1);mt_mod_position_snapshot(&value);assert(!value.is_enabled);mt_mod_position_tick(1800);assert(sends==1);
 read_length=-1;mt_mod_position_init(1);assert(mt_mod_position_snapshot(&value)==ESP_ERR_INVALID_STATE);
 read_length=12;stored[0]=900000001;mt_mod_position_init(1);assert(mt_mod_position_snapshot(&value)==ESP_ERR_INVALID_STATE);
 uint8_t request[13]={1},out[13];uint16_t out_length;
 assert(handle_position(0x28,NULL,0,out,13,&out_length)==SPI_STATUS_BUSY);
 s_owns_radio=true;s_chat_active=true;s_owned_proto=active_proto=LORA_PROTO_MESHTASTIC;
 read_length=0;mt_mod_position_init(1);
 assert(handle_position(0x28,NULL,0,out,12,&out_length)==SPI_STATUS_INVALID_ARG);
 assert(handle_position(0x29,request,12,out,13,&out_length)==SPI_STATUS_INVALID_ARG);
 assert(handle_position(0x29,request,13,out,13,&out_length)==0&&out_length==13&&out[0]==1);
 request[0]=2;assert(handle_position(0x29,request,13,out,13,&out_length)==SPI_STATUS_INVALID_ARG);
 request[0]=0;erase_error=9;assert(handle_position(0x29,request,13,out,13,&out_length)==SPI_STATUS_ERROR);
 erase_error=0;assert(handle_position(0x29,request,13,out,13,&out_length)==0&&out[0]==0);
 s_owned_proto=active_proto=2;
 assert(handle_position(0x2A,NULL,0,out,13,&out_length)==0&&out[0]==1);
 int32_t coordinate;memcpy(&coordinate,out+1,4);assert(coordinate==-230000000);
 request[0]=1;request[9]=1;assert(handle_position(0x2B,request,13,out,13,&out_length)==SPI_STATUS_INVALID_ARG);
 request[9]=0;assert(handle_position(0x2B,request,13,out,13,&out_length)==0);
 assert(handle_position(0x28,NULL,0,out,13,&out_length)==SPI_STATUS_BUSY);
 read_length=0;mt_mod_position_init(1);atomic_flag_test_and_set(&s_writer);assert(mt_mod_position_set_fixed(1,2,3)==ESP_ERR_INVALID_STATE);atomic_flag_clear(&s_writer);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text(source.split('#include')[0]+fixture+body+wire+checks)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('Meshtastic position persistence and snapshot checks passed.')
