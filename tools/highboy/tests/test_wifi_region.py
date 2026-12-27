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

"""Exercise production C5/P4 region services, SPI handler and UART with SDK/transport fakes."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract
C5 = ROOT / "firmware_c5/components/Service"
P4 = ROOT / "firmware_p4/components/Service"
c5 = (C5 / "wifi/wifi_service.c").read_text()
p4 = (P4 / "wifi/wifi_service.c").read_text()
dispatch = (C5 / "spi_bridge/wifi_dispatcher.c").read_text()
console = (P4 / "console/commands/cmd_wifi.c").read_text()
NOTICE = c5.split("#include", 1)[0]

FIXTURE = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "wifi_region.h"
#include "spi_protocol.h"
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define WIFI_COUNTRY_POLICY_AUTO 0
#define WIFI_COUNTRY_POLICY_MANUAL 1
#define WIFI_SECOND_CHAN_NONE 0
#define AP_CONFIG_LOCK_MS 1000
#define REGION_SAFE_LAST_CHANNEL 11U
#define REGION_QUERY_TIMEOUT_MS 1500U
#define REGION_LAST_2G_CHANNEL 14U
#define REGION_CHANNEL_MASK 0x1ffffffeU
#define pdMS_TO_TICKS(ms) (ms)
#define pdTRUE 1
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
static const char *TAG="REGION_TEST";
typedef int wifi_second_chan_t;
typedef struct {char cc[3];uint8_t schan,nchan;int policy;uint32_t wifi_5g_channel_mask;} wifi_country_t;
static wifi_country_t sdk_country,sdk_saved;
static void *s_mutex=(void*)1,*s_hopper_task_handle;
static bool s_is_active,s_is_connected,s_promiscuous_active,s_has_saved_hotspot_state;
static bool lock_fail,locked,wrong_readback,wrong_policy,partial_set;
static int get_calls,get_fail_at,set_calls,set_error,restore_calls,restore_error,channel_error;
static uint8_t channel=1;
static wifi_second_chan_t secondary;
static bool scan_busy,session_busy;
static atomic_bool s_step_busy;
static bool spi_bridge_async_scan_busy(void){return scan_busy;}
static bool session_manager_is_active(void){return session_busy;}
static const char *esp_err_to_name(int err){return err?"fixture failure":"ESP_OK";}
static int xSemaphoreTake(void *mutex,int ticks){assert(mutex==s_mutex&&ticks==AP_CONFIG_LOCK_MS&&!locked);if(lock_fail)return 0;locked=true;return 1;}
static void xSemaphoreGive(void *mutex){assert(mutex==s_mutex&&locked);locked=false;}
static int esp_wifi_get_country(wifi_country_t *out){assert(locked);if(++get_calls==get_fail_at)return ESP_FAIL;*out=sdk_country;return 0;}
static int esp_wifi_get_channel(uint8_t *primary,wifi_second_chan_t *second){assert(locked);*primary=channel;*second=secondary;return channel_error;}
static int esp_wifi_set_country_code(const char *code,bool automatic){
 assert(locked&&!automatic&&wifi_region_find(code)>=0);++set_calls;
 if(!set_error||partial_set){
  memcpy(sdk_country.cc,wrong_readback?"US":code,2);sdk_country.cc[2]=' ';
  sdk_country.policy=wrong_policy?0:1;sdk_country.schan=1;
  sdk_country.nchan=!strcmp(code,"JP")?14:!strcmp(code,"01")||!strcmp(code,"US")?11:13;
  sdk_country.wifi_5g_channel_mask=!strcmp(code,"01")?0x1fe:0x03effffe;sdk_saved=sdk_country;
 }
 return set_error;
}
static int esp_wifi_set_country(const wifi_country_t *country){
 assert(locked);++restore_calls;if(restore_error)return restore_error;sdk_country=sdk_saved=*country;return 0;
}
#define wifi_service_get_region c5_get_region
#define wifi_service_set_region c5_set_region
/* C5 */
#define region_command c5_region_command
/* DISPATCH_TYPE */
/* DISPATCH */
#undef region_command
#undef wifi_service_get_region
#undef wifi_service_set_region
static unsigned rpc_calls;
static int rpc_error,reply_length=-1,corrupt=-1;
static int spi_bridge_send_command(spi_id_t id,const uint8_t *payload,uint8_t length,
 spi_header_t *header,uint8_t *out,size_t capacity,uint32_t timeout){
 ++rpc_calls;assert(timeout==REGION_QUERY_TIMEOUT_MS&&capacity==sizeof(spi_wifi_region_t));
 if(rpc_error)return rpc_error;
 uint8_t data[SPI_MAX_PAYLOAD]={0};wifi_dispatcher_region_response_t response={.payload=data};
 spi_status_t status=c5_region_command(id,payload,length,&response);
 if(status!=SPI_STATUS_OK)return status==SPI_STATUS_BUSY?ESP_ERR_INVALID_STATE:
  status==SPI_STATUS_INVALID_ARG?ESP_ERR_INVALID_ARG:ESP_FAIL;
 assert(response.length<=capacity);memcpy(out,data,response.length);
 header->length=reply_length<0?response.length:reply_length;
 switch(corrupt){case 0:out[0]=2;break;case 1:out[1]='Z';out[2]='Z';break;
 case 2:out[3]=2;break;case 3:out[4]=0;break;case 4:out[5]=0;break;
 case 5:out[4]=14;out[5]=2;break;case 6:out[9]=0x80;break;
 case 7:out[1]='U';out[2]='S';break;case 8:out[3]=0;break;}
 return 0;
}
#define region_command p4_region_command
/* P4 */
#undef region_command
static unsigned led_info,led_warning;
static void led_signal_info(void){++led_info;}
static void led_signal_warning(void){++led_warning;}
static char output[8192];static size_t used;
static int capture(const char *format,...){va_list args;va_start(args,format);int n=vsnprintf(output+used,sizeof(output)-used,format,args);va_end(args);assert(n>=0&&(size_t)n<sizeof(output)-used);used+=(size_t)n;return n;}
#define printf capture
/* CONSOLE */
/* OTHER_COMMANDS */
/* CONSOLE_ROUTER */
#undef printf
static void reset(void){
 sdk_country=(wifi_country_t){.cc={'B','R','I'},.schan=1,.nchan=13,.policy=0,.wifi_5g_channel_mask=0x03effffe};sdk_saved=sdk_country;
 s_mutex=(void*)1;s_hopper_task_handle=NULL;s_is_active=true;s_is_connected=s_promiscuous_active=s_has_saved_hotspot_state=false;
 lock_fail=locked=wrong_readback=wrong_policy=partial_set=false;
 get_calls=get_fail_at=set_calls=set_error=restore_calls=restore_error=channel_error=0;channel=1;secondary=0;
 scan_busy=session_busy=false;atomic_store(&s_step_busy,false);
 rpc_calls=0;rpc_error=0;reply_length=-1;corrupt=-1;used=0;output[0]=0;led_info=led_warning=0;
}
static void unchanged(wifi_country_t old){assert(!memcmp(&old,&sdk_country,sizeof(old)));assert(!memcmp(&old,&sdk_saved,sizeof(old)));assert(!locked);}
int main(void){
 wifi_region_state_t state;reset();
 assert(wifi_region_find(NULL)<0&&wifi_region_find("")<0&&wifi_region_find("B")<0&&wifi_region_find("BRA")<0&&wifi_region_find("br")<0&&wifi_region_find("ZZ")<0);
 for(size_t i=0;i<WIFI_REGION_COUNT;i++)assert(wifi_region_find(WIFI_REGIONS[i].code)==(int)i);
 assert(c5_get_region(NULL)==ESP_ERR_INVALID_ARG);
 assert(c5_set_region(NULL,&state)==ESP_ERR_INVALID_ARG&&c5_set_region("BR",NULL)==ESP_ERR_INVALID_ARG);
 assert(c5_set_region("ZZ",&state)==ESP_ERR_INVALID_ARG&&!set_calls);
 assert(c5_get_region(&state)==ESP_OK&&!strcmp(state.code,"BR")&&state.is_auto&&state.channel_mask==0x03effffe);
 s_mutex=NULL;assert(c5_get_region(&state)==ESP_ERR_INVALID_STATE&&c5_set_region("BR",&state)==ESP_ERR_INVALID_STATE);s_mutex=(void*)1;
 lock_fail=true;assert(c5_get_region(&state)==ESP_ERR_TIMEOUT&&c5_set_region("BR",&state)==ESP_ERR_TIMEOUT);lock_fail=false;
 for(unsigned mode=0;mode<9;mode++){
  reset();wifi_country_t old=sdk_country;
  switch(mode){case 0:s_promiscuous_active=true;break;case 1:s_is_connected=true;break;
  case 2:s_has_saved_hotspot_state=true;break;case 3:s_hopper_task_handle=(void*)1;break;
  case 4:channel=161;break;case 5:channel=0;break;case 6:secondary=1;break;
  case 7:channel_error=ESP_FAIL;break;case 8:get_fail_at=1;break;}
  assert(c5_set_region("US",&state)!=ESP_OK&&!set_calls);unchanged(old);
 }
 for(unsigned mode=0;mode<6;mode++){
  reset();wifi_country_t old=sdk_country;
  switch(mode){case 0:set_error=ESP_FAIL;break;case 1:set_error=ESP_FAIL;partial_set=true;break;
  case 2:get_fail_at=2;break;case 3:wrong_readback=true;break;case 4:wrong_policy=true;break;
  case 5:set_error=ESP_FAIL;restore_error=ESP_FAIL;break;}
  assert(c5_set_region("BR",&state)!=ESP_OK&&restore_calls==1&&!state.code[0]);unchanged(old);
 }
 reset();get_fail_at=1;assert(c5_get_region(&state)==ESP_FAIL&&!state.code[0]&&!locked);
 for(size_t i=0;i<WIFI_REGION_COUNT;i++){
  reset();assert(c5_set_region(WIFI_REGIONS[i].code,&state)==ESP_OK&&!state.is_auto);
  assert(!strcmp(state.code,WIFI_REGIONS[i].code)&&set_calls==1&&get_calls==2&&!restore_calls);
  assert(!memcmp(&sdk_saved,&sdk_country,sizeof(sdk_saved))&&!locked);
 }
 reset();s_is_active=false;channel=161;assert(c5_set_region("BR",&state)==ESP_OK);
 uint8_t out[SPI_MAX_PAYLOAD],code[]={'B','R'};wifi_dispatcher_region_response_t response={.payload=out};
 reset();assert(c5_region_command(SPI_ID_WIFI_REGION_GET,NULL,1,&response)==SPI_STATUS_INVALID_ARG&&response.length==0);
 assert(c5_region_command(SPI_ID_WIFI_REGION_SET,NULL,2,&response)==SPI_STATUS_INVALID_ARG);
 assert(c5_region_command(SPI_ID_WIFI_REGION_SET,code,1,&response)==SPI_STATUS_INVALID_ARG);
 assert(c5_region_command(SPI_ID_WIFI_REGION_SET,code,3,&response)==SPI_STATUS_INVALID_ARG);
 assert(c5_region_command(SPI_ID_WIFI_STOP,NULL,0,&response)==SPI_STATUS_UNSUPPORTED);
 for(unsigned busy=0;busy<3;busy++){
  reset();scan_busy=busy==0;session_busy=busy==1;atomic_store(&s_step_busy,busy==2);
  assert(c5_region_command(SPI_ID_WIFI_REGION_SET,code,2,&response)==SPI_STATUS_BUSY&&!set_calls);
 }
 reset();lock_fail=true;assert(c5_region_command(SPI_ID_WIFI_REGION_GET,NULL,0,&response)==SPI_STATUS_BUSY);
 reset();get_fail_at=1;assert(c5_region_command(SPI_ID_WIFI_REGION_GET,NULL,0,&response)==SPI_STATUS_ERROR);
 reset();uint8_t invalid[]={'Z','Z'};assert(c5_region_command(SPI_ID_WIFI_REGION_SET,invalid,2,&response)==SPI_STATUS_INVALID_ARG);
 for(uint8_t offset=0;offset<WIFI_REGION_COUNT;){
  assert(c5_region_command(SPI_ID_WIFI_REGION_LIST,&offset,1,&response)==SPI_STATUS_OK);
  assert(out[0]==1&&out[1]==WIFI_REGION_COUNT&&out[2]>0&&out[2]<=SPI_WIFI_REGION_PAGE_SIZE);
  size_t at=SPI_WIFI_REGION_LIST_HEADER;uint8_t count=out[2];
  for(uint8_t i=0;i<count;i++){
   const wifi_region_entry_t *entry=&WIFI_REGIONS[offset+i];assert(!memcmp(out+at,entry->code,2));
   size_t n=out[at+2];assert(n==strlen(entry->name)&&!memcmp(out+at+3,entry->name,n));at+=3+n;
  }
  assert(at==response.length&&at<=SPI_MAX_PAYLOAD);offset+=count;
 }
 uint8_t bad_offset=WIFI_REGION_COUNT;
 assert(c5_region_command(SPI_ID_WIFI_REGION_LIST,&bad_offset,1,&response)==SPI_STATUS_INVALID_ARG);
 assert(c5_region_command(SPI_ID_WIFI_REGION_LIST,NULL,1,&response)==SPI_STATUS_INVALID_ARG);
 assert(c5_region_command(SPI_ID_WIFI_REGION_LIST,code,2,&response)==SPI_STATUS_INVALID_ARG);
 reset();assert(wifi_service_get_region(&state)==ESP_OK&&!strcmp(state.code,"BR"));
 assert(wifi_service_set_region("BR",&state)==ESP_OK&&!state.is_auto&&rpc_calls==2);
 assert(wifi_service_set_region(NULL,&state)==ESP_ERR_INVALID_ARG);
 assert(wifi_service_set_region("ZZ",&state)==ESP_ERR_INVALID_ARG);
 assert(wifi_service_get_region(NULL)==ESP_ERR_INVALID_ARG&&rpc_calls==2);
 for(int n=0;n<=11;n++)if(n!=10){reset();reply_length=n;assert(wifi_service_get_region(&state)==ESP_ERR_INVALID_RESPONSE&&!state.code[0]);}
 for(int n=0;n<=6;n++){reset();corrupt=n;assert(wifi_service_get_region(&state)==ESP_ERR_INVALID_RESPONSE);}
 for(int n=7;n<=8;n++){reset();corrupt=n;assert(wifi_service_set_region("BR",&state)==ESP_ERR_INVALID_RESPONSE&&set_calls==1);}
 reset();rpc_error=ESP_ERR_TIMEOUT;assert(wifi_service_set_region("BR",&state)==ESP_ERR_TIMEOUT&&rpc_calls==1&&!set_calls);
 char *help[]={"wifi"},*query[]={"wifi","region"},*list[]={"wifi","region","list"};
 char *save[]={"wifi","region","BR"},*bad[]={"wifi","region","br"},*extra[]={"wifi","region","BR","extra"};
 reset();assert(cmd_wifi(1,help)==0&&strstr(output,"region"));used=0;output[0]=0;
 assert(cmd_wifi(3,list)==0&&strstr(output,"BR  Brazil")&&strstr(output,"US  United States")&&!rpc_calls);
 assert(cmd_wifi(3,bad)==1&&cmd_wifi(4,extra)==1&&!rpc_calls);
 used=0;output[0]=0;assert(cmd_wifi(2,query)==0&&strstr(output,"Wi-Fi region: BR")&&strstr(output,"1-13")&&!led_info);
 used=0;output[0]=0;assert(cmd_wifi(3,save)==0&&strstr(output,"selected country")&&led_info==1);
 reset();session_busy=true;assert(cmd_wifi(3,save)==1&&led_warning==1&&!set_calls);
 puts("PASS: SDK catalog, region persistence/rollback, busy guards, SPI catalog/length validation, P4 decoding and actual UART routing");
 return 0;
}
"""
production_c5 = "\n".join(extract(c5, signature) for signature in (
    "static void region_from_country(const wifi_country_t *country, wifi_region_state_t *out_state) {", "esp_err_t wifi_service_get_region(",
    "esp_err_t wifi_service_set_region("))
production_p4 = "\n".join(extract(p4, signature) for signature in (
    "static esp_err_t region_command(spi_id_t command, const char *code, wifi_region_state_t *out_state) {", "esp_err_t wifi_service_get_region(",
    "esp_err_t wifi_service_set_region("))
type_start = dispatch.index("typedef struct {\n  uint8_t *payload;\n  uint8_t length;")
type_end = dispatch.index("} wifi_dispatcher_region_response_t;", type_start) + len("} wifi_dispatcher_region_response_t;")
router = extract(console, "static int cmd_wifi(")
others = sorted(set(re.findall(r"return (subcmd_\w+)\(", router)) - {"subcmd_region"})
stubs = "\n".join(f"static int {name}(int argc,char **argv){{(void)argc;(void)argv;abort();}}" for name in others)
fixture = FIXTURE.replace("/* C5 */", production_c5).replace("/* P4 */", production_p4)
fixture = fixture.replace("/* DISPATCH_TYPE */", dispatch[type_start:type_end])
fixture = fixture.replace("/* DISPATCH */", extract(dispatch, "static spi_status_t region_command("))
fixture = fixture.replace("/* CONSOLE */", extract(console, "static int subcmd_region("))
fixture = fixture.replace("/* OTHER_COMMANDS */", stubs).replace("/* CONSOLE_ROUTER */", router)
with tempfile.TemporaryDirectory(prefix="highboy-wifi-region-") as temporary:
    work = Path(temporary)
    (work / "esp_rom_crc.h").write_text(NOTICE + "#pragma once\n#include <stdlib.h>\nstatic uint16_t esp_rom_crc16_le(uint16_t crc,const uint8_t *data,uint32_t length){(void)data;(void)length;return crc;}\n")
    (work / "test.c").write_text(NOTICE + fixture)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I" + str(work),
                    "-I" + str(ROOT / "common/metadata"), "-I" + str(P4 / "spi_bridge/include"),
                    str(work / "test.c"), "-o", str(work / "test")], check=True)
    subprocess.run([str(work / "test")], check=True, timeout=20)
