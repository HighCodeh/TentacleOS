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

"""Verify actual Host Link channel payloads, ownership and key exclusion."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
a=source.index('static uint8_t handle_channel(');b=source.index('\n}',a)+2
constants='\n'.join(line for line in source.splitlines() if line.startswith('#define LORA_CHANNEL_'))
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define SPI_ID_LORACFG_CHANNEL_SET 0x25
#define SPI_ID_LORACFG_MC_CHANNEL_GET 0x26
#define SPI_ID_LORACFG_MC_CHANNEL_SET 0x27
#define LORA_PROTO_MESHCORE 2
typedef int lora_proto_t;
#define MT_MAX_CHANNELS 8
#define LORA_PROTO_MESHTASTIC 1
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 4
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
typedef struct{bool is_used;int role;uint8_t psk[16],hash;char name[32];uint32_t id;}mt_channel_t;
typedef struct{bool is_used;uint8_t hash,secret[16];char name[32];}meshcore_channel_t;
static atomic_bool s_chat_active=true,s_owns_radio=true;
static int s_owned_proto=1,active=1,save_error,reads,writes;
static int lora_session_active(void){return active;}
static int mt_channel_snapshot(int index,mt_channel_t *out){assert(index<8);reads++;memset(out,0,sizeof(*out));memset(out->psk,0xee,16);strcpy(out->name,"abc");out->is_used=true;out->role=1;out->hash=42;out->id=0x12345678;return 0;}
static int mt_channel_rename(int index,const char *name){assert(index==1&&!strcmp(name,"xyz"));writes++;return save_error;}
static int mt_channel_disable(int index){assert(index==1);writes++;return save_error;}
static int meshcore_channel_snapshot(int index,meshcore_channel_t *out){assert(index<8);reads++;memset(out,0,sizeof(*out));memset(out->secret,0xee,16);strcpy(out->name,"abc");out->is_used=true;out->hash=42;return 0;}
static int meshcore_channel_rename(int index,const char *name){return mt_channel_rename(index,name);}
static int meshcore_channel_save(int index,const char *name,const uint8_t *secret){assert(!name&&!secret);return mt_channel_disable(index);}
static void put_u32(uint8_t *out,uint32_t value){memcpy(out,&value,4);}
static void led_signal_warning(void){}
static void led_signal_info(void){}
"""
test=r"""
int main(void){
 uint8_t payload[]={1,1,'x','y','z'},out[64];uint16_t length=0;
 assert(handle_channel(0x24,payload,1,out,64,&length)==SPI_STATUS_OK&&length==12);
 assert(out[0]==1&&out[1]==1&&out[2]==1&&out[3]==42&&out[8]==3&&!memcmp(out+9,"abc",3));
 for(unsigned i=0;i<length;i++)assert(out[i]!=0xee);
 for(unsigned cap=0;cap<12;cap++)assert(handle_channel(0x24,payload,1,out,cap,&length)==SPI_STATUS_ERROR);
 assert(handle_channel(0x24,payload,2,out,64,&length)==SPI_STATUS_INVALID_ARG);
 assert(handle_channel(0x25,payload,5,out,64,&length)==SPI_STATUS_OK&&writes==1);
 save_error=77;assert(handle_channel(0x25,payload,5,out,64,&length)==SPI_STATUS_ERROR);
 save_error=ESP_ERR_INVALID_STATE;assert(handle_channel(0x25,payload,5,out,64,&length)==SPI_STATUS_BUSY);
 payload[1]=0;save_error=0;assert(handle_channel(0x25,payload,2,out,64,&length)==SPI_STATUS_OK);
 assert(handle_channel(0x25,payload,3,out,64,&length)==SPI_STATUS_INVALID_ARG);
 payload[1]=1;assert(handle_channel(0x25,payload,2,out,64,&length)==SPI_STATUS_INVALID_ARG);
 payload[2]=0;assert(handle_channel(0x25,payload,5,out,64,&length)==SPI_STATUS_INVALID_ARG);
 payload[0]=8;assert(handle_channel(0x24,payload,1,out,64,&length)==SPI_STATUS_INVALID_ARG);
 payload[0]=1;int before=reads;s_owns_radio=false;assert(handle_channel(0x24,payload,1,out,64,&length)==SPI_STATUS_BUSY&&reads==before);
 s_owns_radio=true;active=2;assert(handle_channel(0x24,payload,1,out,64,&length)==SPI_STATUS_BUSY);
 s_owned_proto=2;
 assert(handle_channel(0x26,payload,1,out,64,&length)==SPI_STATUS_OK&&length==12);
 assert(out[1]==1&&out[2]==0&&out[3]==42&&out[4]==0&&out[8]==3);
 for(unsigned i=0;i<length;i++)assert(out[i]!=0xee);
 for(unsigned cap=0;cap<12;cap++)assert(handle_channel(0x26,payload,1,out,cap,&length)==SPI_STATUS_ERROR);
 payload[1]=1;payload[2]='x';assert(handle_channel(0x27,payload,5,out,64,&length)==SPI_STATUS_OK);
 save_error=77;assert(handle_channel(0x27,payload,5,out,64,&length)==SPI_STATUS_ERROR);
 payload[1]=0;save_error=0;assert(handle_channel(0x27,payload,2,out,64,&length)==SPI_STATUS_OK);
 active=1;assert(handle_channel(0x26,payload,1,out,64,&length)==SPI_STATUS_BUSY);
 puts("Channel wire bounds, ownership, checked saves and PSK exclusion passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+constants+'\n'+source[a:b]+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
