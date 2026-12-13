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

"""Check production Data envelope dispatch and concurrent nonzero packet identifiers."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
module=(root/'firmware_p4/components/Applications/LoRa/meshtastic/mt_modules.c').read_text()
mesh=(root/'firmware_p4/components/Applications/LoRa/meshtastic/meshtastic_mesh.c').read_text()
header=(root/'firmware_p4/components/Applications/LoRa/meshtastic/include/mt_modules.h').read_text()
types=header[header.index('typedef enum'):header.index('/**\n * @brief Initialize')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <pthread.h>
#define ESP_LOGW(...) ((void)0)
static uint32_t s_our_node=7;
static unsigned received,acks;
static mt_packet_meta_t captured;
static void receive(const mt_packet_meta_t *meta,const uint8_t *payload,uint16_t length){(void)payload;(void)length;captured=*meta;received++;}
static void text(const mt_packet_meta_t *meta,const uint8_t *payload,uint16_t length,bool compressed){(void)compressed;receive(meta,payload,length);}
#define mt_mod_text_on_received text
#define mt_mod_position_on_received receive
#define mt_mod_nodeinfo_on_received receive
#define mt_mod_routing_on_received receive
#define mt_mod_admin_on_received receive
#define mt_mod_traceroute_on_received receive
#define mt_mod_telemetry_on_received receive
#define mt_mod_keyverify_on_received receive
#define mt_mod_neighborinfo_on_received receive
static void *mt_nodedb_get(uint32_t node){(void)node;return &captured;}
static void mt_mod_nodeinfo_request(uint32_t node){(void)node;}
static void mt_mod_routing_maybe_send_ack(const mt_packet_meta_t *meta){(void)meta;acks++;}
static uint32_t esp_random(void){return 0;}
"""
checks=r"""
#define THREADS 4
#define PER_THREAD 10000
static uint32_t ids[THREADS*PER_THREAD];
static void *worker(void *arg){uint32_t *out=arg;for(int i=0;i<PER_THREAD;i++)out[i]=next_packet_id();return NULL;}
static int compare(const void *a,const void *b){uint32_t x=*(const uint32_t*)a,y=*(const uint32_t*)b;return (x>y)-(x<y);}
int main(void){
 const uint8_t valid[]={8,70,18,0,24,1,53,0x78,0x56,0x34,0x12};
 mt_packet_meta_t meta={.from=8,.to=7,.want_ack=true};
 mt_modules_dispatch(&meta,valid,sizeof(valid));assert(received==1&&acks==1&&captured.want_response&&captured.request_id==0x12345678);
 const uint8_t plain[]={8,70,18,0};meta.want_response=true;meta.request_id=99;
 mt_modules_dispatch(&meta,plain,sizeof(plain));assert(received==2&&!captured.want_response&&captured.request_id==0);
 const uint8_t bad[]={8,70,18,0,18,0xFF,0xFF,0xFF,0xFF,0x1F};
 mt_modules_dispatch(&meta,bad,sizeof(bad));assert(received==2);
 for(size_t size=7;size<sizeof(valid);size++){uint8_t *copy=malloc(size);memcpy(copy,valid,size);mt_modules_dispatch(&meta,copy,size);free(copy);assert(received==2);}
 uint32_t port,request;const uint8_t *payload;uint16_t length;
 const uint8_t overflow[]={8,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,2};
 assert(!mt_parse_data(overflow,sizeof(overflow),&port,&payload,&length,&request));
 assert(!mt_parse_data(NULL,1,&port,&payload,&length,&request));
 pthread_t threads[THREADS];for(int i=0;i<THREADS;i++)assert(!pthread_create(&threads[i],NULL,worker,ids+i*PER_THREAD));for(int i=0;i<THREADS;i++)pthread_join(threads[i],NULL);
 qsort(ids,THREADS*PER_THREAD,sizeof(uint32_t),compare);uint32_t *flat=ids;for(int i=0;i<THREADS*PER_THREAD;i++)assert(flat[i]==(uint32_t)i+1);
 atomic_store(&s_tx_pkt_id,UINT32_MAX);assert(next_packet_id()==1);
}
"""
common='#include <stdint.h>\n#include <stdbool.h>\n'
parser=module[module.index('#define DATA_VARINT_BYTES'):module.index('esp_err_t mt_modules_init')]
dispatch=module[module.index('void mt_modules_dispatch'):module.index('void mt_modules_tick')]
ids=mesh[mesh.index('static _Atomic uint32_t s_tx_pkt_id'):mesh.index('static uint16_t build_wire_packet',mesh.index('static _Atomic uint32_t s_tx_pkt_id'))]
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(module.split('#include')[0]+common+types+fixture+parser+dispatch+ids+checks)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-pthread',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Meshtastic envelope dispatch and concurrent packet identifiers passed.')
