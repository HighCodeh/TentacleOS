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

"""Exercise bounded native Meshtastic catalog and owner-gated saves."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/host_link/host_link_lora.c').read_text()
constants='\n'.join(line for line in source.splitlines() if line.startswith('#define LORA_MT_'))
a=source.index('static uint8_t handle_mt_config(')
b=source.index('\n}',a)+2
body=constants+'\n'+source[a:b]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>
typedef int mt_role_t;
#define MT_ROLE_COUNT 2
typedef int esp_err_t;typedef int mt_preset_t;typedef int mt_region_t;
typedef struct{const char *name;}mt_preset_info_t;typedef mt_preset_info_t mt_region_info_t;
#define SPI_ID_LORACFG_MESHTASTIC_SET 0x23
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 8
#define LORA_PROTO_MESHTASTIC 1
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static atomic_bool s_chat_active,s_owns_radio;
static int s_owned_proto=1,active=1,selected,save_error,saves,infos,warnings;
static mt_preset_info_t entries[]={{"FIRST"},{"SECOND"}};
static int lora_session_active(void){return active;}
static int mt_preset_count(void){return 2;}
static int mt_region_count(void){return 2;}
static int mt_preset_current(void){return selected;}
static int mt_region_current(void){return selected;}
static int mt_role_current(void){return selected;}
static const char *mt_role_name(int id){return id>=0&&id<2?entries[id].name:NULL;}
static const mt_preset_info_t *mt_preset_info(int i){return i>=0&&i<2?&entries[i]:NULL;}
static const mt_region_info_t *mt_region_info(int i){return mt_preset_info(i);}
static int mt_preset_save(int id){saves++;return id>=2?ESP_ERR_INVALID_ARG:save_error;}
static int mt_region_save(int id){return mt_preset_save(id);}
static int mt_role_save(int id){return mt_preset_save(id);}
static void led_signal_warning(void){warnings++;}
static void led_signal_info(void){infos++;}
"""
test=r"""
int main(void){
 uint8_t payload[2]={0,1},out[64];uint16_t length=0;
 assert(handle_mt_config(0x22,payload,1,out,64,&length)==SPI_STATUS_BUSY);
 s_chat_active=true;s_owns_radio=true;
 assert(handle_mt_config(0x22,NULL,1,out,64,&length)==SPI_STATUS_INVALID_ARG);
 assert(handle_mt_config(0x22,payload,2,out,64,&length)==SPI_STATUS_INVALID_ARG);
 for(unsigned cap=0;cap<18;cap++)assert(handle_mt_config(0x22,payload,1,out,cap,&length)==SPI_STATUS_ERROR);
 memset(out,0xcc,64);assert(handle_mt_config(0x22,payload,1,out,64,&length)==SPI_STATUS_OK&&length==18);
 assert(out[0]==0&&out[1]==0&&out[2]==2&&out[3]==0&&out[4]==5&&!memcmp(out+5,"FIRST",5));assert(out[10]==1&&out[11]==6&&!memcmp(out+12,"SECOND",6)&&out[18]==0xcc);
 payload[0]=1;assert(handle_mt_config(0x22,payload,1,out,64,&length)==0&&out[0]==1);
 selected=2;assert(handle_mt_config(0x22,payload,1,out,64,&length)==SPI_STATUS_ERROR);selected=0;
 assert(handle_mt_config(0x23,payload,2,out,64,&length)==0&&saves==1&&infos==1);
 save_error=77;assert(handle_mt_config(0x23,payload,2,out,64,&length)==SPI_STATUS_ERROR&&warnings==1);
 payload[1]=2;assert(handle_mt_config(0x23,payload,2,out,64,&length)==SPI_STATUS_INVALID_ARG);
 int before=saves;s_owned_proto=2;assert(handle_mt_config(0x23,payload,2,out,64,&length)==SPI_STATUS_BUSY&&saves==before);
 s_owned_proto=1;active=2;assert(handle_mt_config(0x22,payload,1,out,64,&length)==SPI_STATUS_BUSY);
 payload[0]=2;payload[1]=1;active=1;s_owned_proto=1;save_error=0;selected=0;
 assert(handle_mt_config(0x22,payload,1,out,64,&length)==SPI_STATUS_OK&&out[0]==2);
 assert(handle_mt_config(0x23,payload,2,out,64,&length)==SPI_STATUS_OK);
 puts("Meshtastic catalog bounds, selection, radio ownership and checked saves passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+body+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
