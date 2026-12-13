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

"""Check production peer-key lookup and Companion wire admission."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Applications/LoRa/session/lora_session.c').read_text()
lookup=source[source.index('esp_err_t lora_session_peer_key('):source.index('esp_err_t lora_session_nodes_snapshot(')]
wire=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
wire=wire[wire.index('static uint8_t handle_peer_key('):wire.index('static uint8_t handle_trace(')]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef int lora_proto_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NOT_FOUND 3
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define LORA_PROTO_MESHTASTIC 1
#define LORA_PROTO_MESHCORE 2
#define LORA_SESSION_PUBLIC_KEY_BYTES 32
static int proto=1,error;
static atomic_bool s_chat_active,s_owns_radio;
static lora_proto_t s_owned_proto=1;
typedef struct{uint32_t num;bool has_public_key;uint8_t public_key[32];} mt_node_entry_t;
typedef struct{uint8_t pub_key[32];} meshcore_contact_t;
static mt_node_entry_t node={.num=0x12345678,.has_public_key=true,.public_key={9}};
static meshcore_contact_t contact={.pub_key={8}};
static lora_proto_t lora_session_active(void){return proto;}
static int mt_nodedb_snapshot(uint16_t index,mt_node_entry_t *out,uint16_t *count){assert(index==0);*count=1;if(error)return error;if(out)*out=node;return 0;}
static int meshcore_contacts_snapshot(uint16_t index,meshcore_contact_t *out,uint16_t *count){assert(index==0);*count=1;if(error)return error;if(out)*out=contact;return 0;}
"""
checks=r"""
int main(void){
 uint8_t peer[]={0x12,0x34,0x56,0x78},key[32];bool has=false;
 assert(lora_session_peer_key(peer,4,key,&has)==0&&has&&key[0]==9);
 node.has_public_key=false;memset(key,0xFF,32);assert(lora_session_peer_key(peer,4,key,&has)==0&&!has);for(int i=0;i<32;i++)assert(key[i]==0);
 peer[0]=0;assert(lora_session_peer_key(peer,4,key,&has)==ESP_ERR_NOT_FOUND);peer[0]=0x12;
 error=9;assert(lora_session_peer_key(peer,4,key,&has)==9&&!has);error=0;
 proto=2;assert(lora_session_peer_key(peer,4,key,&has)==ESP_ERR_INVALID_ARG);
 assert(lora_session_peer_key(contact.pub_key,32,key,&has)==0&&has&&key[0]==8);
 uint8_t request[]={4,0x12,0x34,0x56,0x78},out[34];uint16_t length=0;
 memset(out,0xAA,sizeof(out));assert(handle_peer_key(request,5,out,34,&length)==SPI_STATUS_BUSY);
 s_chat_active=true;s_owns_radio=true;assert(handle_peer_key(request,5,out,34,&length)==SPI_STATUS_BUSY);
 proto=1;assert(handle_peer_key(request,5,out,32,&length)==SPI_STATUS_INVALID_ARG);
 assert(handle_peer_key(request,4,out,34,&length)==SPI_STATUS_INVALID_ARG);
 node.has_public_key=true;assert(handle_peer_key(request,5,out,34,&length)==0&&length==33&&out[0]==1&&out[1]==9&&out[33]==0xAA);
 error=9;assert(handle_peer_key(request,5,out,34,&length)==SPI_STATUS_ERROR);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(source.split('#include')[0]+fixture+lookup+wire+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('LoRa peer-key lookup and wire checks passed.')
