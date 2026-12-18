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

"""Exercise production Companion scan pacing, band preservation and bounded PSRAM merging."""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/wifi/wifi_service.c").read_text()
license_notice = source[:source.index("#include")]
function = source[re.search(r"static\s+esp_err_t\s+scan_with_companion_ap\(", source).start():source.index("void wifi_service_scan_ex(")]
channels = source[source.index("static const uint8_t s_scan_channels[]"):source.index("void wifi_service_init(")]
defines = "\n".join(re.findall(r"^#define SCAN_(?:COMPANION|DFS)_\w+\s+.+$", source, re.M))
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
#define ESP_ERR_INVALID_ARG 3
#define ESP_FAIL 4
#define ESP_LOGE(...) ((void)0)
static int64_t now_us,summary_total,summary_max;
static unsigned summary_calls,summary_channel,summary_error,summaries;
static void summary(const char *tag,const char *fmt,long long total,unsigned calls,long long maximum,unsigned channel,unsigned error){(void)tag;(void)fmt;summary_total=total;summary_calls=calls;summary_max=maximum;summary_channel=channel;summary_error=error;summaries++;}
#define TAG "test"
#define ESP_LOGI summary
static int64_t esp_timer_get_time(void){return now_us;}
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define WIFI_SCAN_LIST_SIZE 4
#define SPI_WIFI_SCAN_2G_SLOTS 14
#define SPI_WIFI_SCAN_SLOT_COUNT 42
#define SPI_WIFI_BAND_DUAL 0
#define SPI_WIFI_BAND_2G 1
#define SPI_WIFI_BAND_5G 2
#define WIFI_BAND_MODE_AUTO 0
#define WIFI_BAND_MODE_2G_ONLY 1
#define WIFI_BAND_MODE_5G_ONLY 2
#define WIFI_SCAN_TYPE_PASSIVE 1
#define WIFI_SCAN_TYPE_ACTIVE 0
#define pdMS_TO_TICKS(value) (value)
typedef int esp_err_t;
typedef int wifi_band_mode_t;
typedef struct {uint8_t bssid[6];char ssid[33];int8_t rssi;uint8_t primary;} wifi_ap_record_t;
typedef struct {uint8_t channel;bool show_hidden;int scan_type;
 uint8_t home_chan_dwell_time;bool coex_background_scan;
 union {struct {unsigned min,max;} active;unsigned passive;} scan_time;} wifi_scan_config_t;
static bool s_companion_ap_ready=true,s_is_active=true;
static wifi_ap_record_t storage[WIFI_SCAN_LIST_SIZE],*s_stored_aps=storage;
static uint16_t s_stored_ap_count;
static bool fail_alloc,fail_band,fail_scan,fail_results,merge_mode,ssid_mode,requested_passive;
static unsigned scans,pauses,clears,allocations,releases,channels_2g,channels_5g;
static int active_band=WIFI_BAND_MODE_AUTO;
static uint8_t current_channel;
static void *heap_caps_calloc(size_t count,size_t size,unsigned caps){
 assert(count==WIFI_SCAN_LIST_SIZE&&caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(fail_alloc)return NULL;allocations++;return calloc(count,size);
}
static void release(void *memory){assert(memory);releases++;free(memory);}
#define free release
static int esp_wifi_get_band_mode(int *band){*band=active_band;return fail_band?ESP_FAIL:ESP_OK;}
static int esp_wifi_scan_start(const wifi_scan_config_t *config,bool blocking){
 assert(blocking&&config->channel!=0&&config->show_hidden);
 assert(config->home_chan_dwell_time==120&&config->coex_background_scan);
 assert(scans==0||pauses+1>=scans); // rejected channel 14 needs no RF dwell
 current_channel=config->channel;scans++;now_us+=current_channel==6?750000:100000;
 if(config->scan_type==WIFI_SCAN_TYPE_PASSIVE)assert(config->scan_time.passive<=120);
 else assert(config->scan_time.active.min<=config->scan_time.active.max&&config->scan_time.active.max<=120);
 if(current_channel<=14)channels_2g++;else channels_5g++;
 assert(config->scan_type==((requested_passive||(current_channel>=52&&current_channel<=144))?WIFI_SCAN_TYPE_PASSIVE:WIFI_SCAN_TYPE_ACTIVE));
 if(fail_scan)return ESP_FAIL;
 return current_channel==14?ESP_ERR_INVALID_ARG:ESP_OK;
}
static int esp_wifi_scan_get_ap_records(uint16_t *count,wifi_ap_record_t *records){
 assert(*count==WIFI_SCAN_LIST_SIZE);
 if(fail_results)return ESP_FAIL;
 *count=1;memset(records,0,sizeof(*records));
 records[0].bssid[0]=merge_mode?1:current_channel;
 records[0].primary=current_channel;records[0].rssi=-(int8_t)(current_channel%50+20);
 if(ssid_mode){
  if(current_channel!=1&&current_channel!=6&&current_channel!=11){*count=0;return ESP_OK;}
  strcpy(records[0].ssid,current_channel==1?"Sandrinha":"sandrinha");
 }
 return ESP_OK;
}
static int esp_wifi_clear_ap_list(void){clears++;return ESP_OK;}
static void vTaskDelay(unsigned ticks){assert(ticks==500);pauses++;now_us+=(int64_t)ticks*1000;}
"""
tests=r"""
static void reset(void){
 now_us=0;summaries=0;
 fail_alloc=fail_band=fail_scan=fail_results=merge_mode=ssid_mode=requested_passive=false;
 scans=pauses=clears=allocations=releases=channels_2g=channels_5g=0;
 s_stored_ap_count=3;s_stored_aps=storage;s_companion_ap_ready=s_is_active=true;
 active_band=WIFI_BAND_MODE_AUTO;memset(storage,0,sizeof(storage));
}
int main(void){
 reset();ssid_mode=true;assert(scan_with_companion_ap(0,false,100,300)==ESP_OK);
 assert(s_stored_ap_count==3);
 assert(!strcmp(storage[0].ssid,"Sandrinha"));
 assert(!strcmp(storage[1].ssid,"sandrinha")&&!strcmp(storage[2].ssid,"sandrinha"));
 assert(memcmp(storage[1].bssid,storage[2].bssid,6)!=0);
 reset();assert(scan_with_companion_ap(0,false,100,300)==ESP_OK);
 assert(scans==42&&pauses==41&&channels_2g==14&&channels_5g==28);
 assert(now_us==42*100000LL+650000LL+41*500000LL);
 assert(summaries==1&&summary_total==now_us&&summary_calls==42&&summary_max==750000&&summary_channel==6&&summary_error==ESP_OK);
 assert(s_stored_ap_count==WIFI_SCAN_LIST_SIZE&&allocations==1&&releases==1);
 for(unsigned i=0;i<s_stored_ap_count;i++)for(unsigned j=i+1;j<s_stored_ap_count;j++)
  assert(memcmp(storage[i].bssid,storage[j].bssid,6));
 reset();merge_mode=true;assert(scan_with_companion_ap(0,false,100,300)==ESP_OK);
 assert(s_stored_ap_count==1&&storage[0].primary==177);
 reset();assert(scan_with_companion_ap(1,false,20,20)==ESP_OK);
 assert(channels_2g==14&&channels_5g==0);
 reset();requested_passive=true;assert(scan_with_companion_ap(2,true,1500,1500)==ESP_OK);
 assert(channels_2g==0&&channels_5g==28);
 reset();active_band=WIFI_BAND_MODE_2G_ONLY;assert(scan_with_companion_ap(0,false,100,300)==ESP_OK);
 assert(channels_2g==14&&channels_5g==0&&active_band==WIFI_BAND_MODE_2G_ONLY);
 reset();active_band=WIFI_BAND_MODE_5G_ONLY;assert(scan_with_companion_ap(0,false,100,300)==ESP_OK);
 assert(channels_2g==0&&channels_5g==28&&active_band==WIFI_BAND_MODE_5G_ONLY);
 bool *faults[]={&fail_alloc,&fail_band,&fail_scan,&fail_results};
 for(unsigned i=0;i<sizeof(faults)/sizeof(faults[0]);i++){
  reset();*faults[i]=true;assert(scan_with_companion_ap(0,false,100,300)!=ESP_OK);assert(summaries==1&&summary_error!=ESP_OK&&summary_total==now_us);
  assert(s_stored_ap_count==0&&allocations==releases);
 }
 reset();s_is_active=false;assert(scan_with_companion_ap(0,false,100,300)==ESP_ERR_INVALID_STATE);
 assert(scans==0&&allocations==0);
 reset();s_stored_aps=NULL;assert(scan_with_companion_ap(0,false,100,300)==ESP_ERR_INVALID_STATE);
 assert(scans==0&&allocations==0);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/"test.c").write_text(license_notice+fixture+defines+"\n"+channels+function+tests)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True)
dispatcher = (ROOT / "firmware_c5/components/Service/spi_bridge/wifi_dispatcher.c").read_text()
start = dispatcher.index("static spi_status_t start_ap_scan(")
end = dispatcher.index("static void scan_fn_app_client(", start)
case_start = dispatcher.index("    case SPI_ID_WIFI_APP_SCAN_AP:")
case_end = dispatcher.index("    case SPI_ID_WIFI_APP_SCAN_CLIENT:", case_start)
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#define SPI_STATUS_OK 0
#define SPI_STATUS_BUSY 1
#define SPI_STATUS_ERROR 2
#define SPI_ID_WIFI_APP_SCAN_AP 42
#define SPI_ID_WIFI_APP_SCAN_AP_DETAIL 43
typedef int spi_status_t;
static bool session,async_busy,has_storage=true,start_ok=true;
static atomic_bool s_step_busy;
static unsigned alloc_calls,start_calls;
static void (*worker)(void);
static bool session_manager_is_active(void){return session;}
static bool spi_bridge_async_scan_busy(void){return async_busy;}
static bool ensure_scan_storage(void){alloc_calls++;return has_storage;}
static void scan_fn_app_ap(void){}
static void scan_fn_app_ap_detail(void){}
static bool spi_bridge_async_scan_start(void (*fn)(void)){start_calls++;worker=fn;return start_ok;}
"""
tests = r"""
static int dispatch(int id){switch(id){/*CASES*/default:return SPI_STATUS_ERROR;}}
int main(void){
 for(unsigned detail=0;detail<2;detail++){
  int id=detail?SPI_ID_WIFI_APP_SCAN_AP_DETAIL:SPI_ID_WIFI_APP_SCAN_AP;
  session=true;assert(dispatch(id)==SPI_STATUS_BUSY);session=false;
  async_busy=true;assert(dispatch(id)==SPI_STATUS_BUSY);async_busy=false;
  s_step_busy=true;assert(dispatch(id)==SPI_STATUS_BUSY);s_step_busy=false;
  assert(alloc_calls==0&&start_calls==0);
  has_storage=false;assert(dispatch(id)==SPI_STATUS_ERROR&&start_calls==0);has_storage=true;
  assert(dispatch(id)==SPI_STATUS_OK&&start_calls==1);
  assert(worker==(detail?scan_fn_app_ap_detail:scan_fn_app_ap));
  start_ok=false;assert(dispatch(id)==SPI_STATUS_BUSY);start_ok=true;
  alloc_calls=start_calls=0;
 }
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/"test.c").write_text(license_notice+fixture+dispatcher[start:end]+tests.replace("/*CASES*/",dispatcher[case_start:case_end]))
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True)
print("Companion Wi-Fi pacing, band preservation, PSRAM cleanup and capture ownership tests passed")
