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

"""Verify packet-ID registration precedes production queue admission."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
src=(root/'firmware_p4/components/Applications/LoRa/meshtastic/meshtastic_mesh.c').read_text()
body=src[src.index('esp_err_t meshtastic_mesh_send_data_tracked('):src.index('esp_err_t meshtastic_mesh_send(const')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
typedef bool (*meshtastic_mesh_packet_cb_t)(uint32_t,void*);
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_INVALID_SIZE 4
#define MESH_HEADLESS 1
#define MT_PORT_ROUTING 5
#define MT_PORT_NODEINFO 4
#define MT_PORT_POSITION 3
#define MT_PORT_TRACEROUTE 70
#define MT_WANT_ACK_MASK 8
#define MESH_PRIO_ACK 1
#define MESH_PRIO_ALERT 2
#define MESH_PRIO_HIGH 3
#define MESH_PRIO_DEFAULT 4
#define MESH_PRIO_BACKGROUND 5
#define ESP_LOGI(...) ((void)0)
typedef struct {bool has_public_key;uint8_t public_key[32];} mt_node_entry_t;
static uint32_t s_node_num=7,registered;
static int queued,dedups,retries;
static bool allow=true,queue_ok=true,wire_ok=true;
static uint16_t enc_field_varint(uint8_t *out,uint8_t field,uint32_t value){(void)field;(void)value;out[0]=0;return 1;}
static uint16_t enc_field_fixed32(uint8_t *out,uint8_t field,uint32_t value){return enc_field_varint(out,field,value);}
static uint16_t enc_field_bytes(uint8_t *out,uint8_t field,const uint8_t *value,uint16_t length){(void)value;return enc_field_varint(out,field,length);}
static const mt_node_entry_t *mt_nodedb_get(uint32_t node){(void)node;return NULL;}
static uint16_t build_wire_packet(uint8_t *out,uint32_t to,uint8_t channel,uint8_t hop,const uint8_t *data,uint16_t length,uint32_t *id,const uint8_t *peer){(void)to;(void)channel;(void)hop;(void)data;(void)length;(void)peer;memset(out,0,16);*id=123;return wire_ok?16:0;}
static void dedup_add(uint32_t from,uint32_t id){(void)from;assert(id==123);dedups++;}
static void retry_track(uint32_t id,uint32_t to,uint8_t channel,uint8_t hop,const uint8_t *wire,uint16_t length){(void)id;(void)to;(void)channel;(void)hop;(void)wire;(void)length;retries++;}
static bool tx_queue_push(const uint8_t *wire,uint16_t length,uint8_t priority,uint32_t delay){(void)wire;(void)length;(void)priority;(void)delay;assert(registered==123);queued++;return queue_ok;}
static bool track(uint32_t id,void *context){assert(context==&registered);assert(queued==0&&dedups==0);registered=id;return allow;}
"""
checks=r"""
int main(void){
 uint8_t empty=0;
 allow=false;assert(meshtastic_mesh_send_data_tracked(8,0,3,70,&empty,0,0,false,true,track,&registered)==ESP_ERR_INVALID_STATE);assert(!queued&&!dedups&&!retries);
 allow=true;queue_ok=false;assert(meshtastic_mesh_send_data_tracked(8,0,3,70,&empty,0,0,false,true,track,&registered)==ESP_FAIL);assert(queued==1);
 queued=dedups=0;queue_ok=true;assert(meshtastic_mesh_send_data_tracked(8,0,3,70,&empty,0,0,false,true,track,&registered)==ESP_OK);assert(queued==1);
 queued=dedups=registered=0;wire_ok=false;assert(meshtastic_mesh_send_data_tracked(8,0,3,70,&empty,0,0,false,true,track,&registered)==ESP_ERR_INVALID_ARG);assert(!registered&&!queued);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(src.split('#include')[0]+fixture+body+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Tracked Meshtastic send admission and failure checks passed.')
