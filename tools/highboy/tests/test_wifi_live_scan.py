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

"""Exercise production live scan with mocked SPI/FreeRTOS and sanitizers."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_p4/components/Applications/wifi"
SANITIZERS = os.environ.get("HIGHBOY_SANITIZERS", "address,undefined")
NOTICE = (SOURCE / "wifi_live_scan.c").read_text().split("#include")[0]
COMMON = r"""
#ifndef LIVE_TEST_FAKES_H
#define LIVE_TEST_FAKES_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define EXT_RAM_BSS_ATTR
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define portMUX_INITIALIZER_UNLOCKED 0
typedef int portMUX_TYPE;
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
#define SYS_CORE_RADIO 0
#define SYS_PRIO_SERVICE_LO 4
#define WIFI_SCAN_LIST_SIZE 64
typedef struct { uint8_t ssid[33], bssid[6], primary, authmode,second,pairwise_cipher,group_cipher; int8_t rssi; bool phy_11a,phy_11b,phy_11g,phy_11n,phy_11ac,phy_11ax,phy_lr,wps;struct {char cc[3];} country; } wifi_ap_record_t;
static bool save_ok = true;
static bool ap_scanner_save_snapshot(const wifi_ap_record_t *records, uint16_t count) {
 (void)records;(void)count;return save_ok;
}
static void (*task_fn)(void *);
static bool allocation_fails;
static int64_t now_us;
static int delete_count;
static int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, int stack,
 void *arg, int priority, void *handle, int core) {
 (void)name;(void)stack;(void)arg;(void)handle;
 assert(priority==SYS_PRIO_SERVICE_LO && core==SYS_CORE_RADIO);
 task_fn=fn; return allocation_fails ? 0 : pdPASS;
}
static void vTaskDelay(int ms) { now_us += (int64_t)ms * 1000; }
static void vTaskDelete(void *task) { assert(task==NULL);delete_count++; }
static int64_t esp_timer_get_time(void) { return now_us; }
#include "spi_protocol.h"
static esp_err_t spi_bridge_send_command(spi_id_t id, const uint8_t *payload, uint8_t len,
 spi_header_t *header, uint8_t *out, size_t capacity, uint32_t timeout);
#endif
"""
TEST = r"""
#include "wifi_live_scan.c"
#include <stdio.h>
static int mode, starts, polls, records, stop_after, step_polls;
static uint8_t first_slot, last_slot;
static esp_err_t spi_bridge_send_command(spi_id_t id, const uint8_t *payload, uint8_t len,
 spi_header_t *header, uint8_t *out, size_t capacity, uint32_t timeout) {
 assert(timeout>0);
 if(id==SPI_ID_WIFI_SCAN_STEP) {
   assert(len==1);last_slot=*payload;if(starts==0)first_slot=last_slot;
   starts++;step_polls=0;
   if(mode==4) return ESP_ERR_INVALID_STATE;
   return ESP_OK;
 }
 if(id==SPI_ID_WIFI_SCAN_STEP_STATUS) {
   polls++;step_polls++;
   assert(capacity==sizeof(spi_wifi_scan_step_status_t));
   spi_wifi_scan_step_status_t status={0};
   if(mode==5) status.busy=1;
   if(mode==2 && step_polls<3) {status.busy=1;wifi_live_scan_stop();}
   status.count=(mode==0 || mode==1 || mode==6 || mode==9 || mode==10) ? 1 : 0;
   if(mode==7) status.count=WIFI_SCAN_LIST_SIZE+1;
   memcpy(out,&status,sizeof(status));header->length=sizeof(status);
   if(mode==3) header->length--;
   if(mode==8) status.error=ESP_ERR_TIMEOUT;
   if(mode==8) memcpy(out,&status,sizeof(status));
   if(stop_after && starts>=stop_after) wifi_live_scan_stop();
   return ESP_OK;
 }
 assert(id==SPI_ID_WIFI_SCAN_STEP_RECORD);
 if(mode==9) {
   if(len==sizeof(spi_wifi_scan_detail_request_t))return ESP_ERR_INVALID_ARG;
   assert(len==sizeof(uint16_t)&&capacity==sizeof(spi_wifi_scan_record_t));
   spi_wifi_scan_record_t old={.channel=6,.authmode=3};strcpy((char*)old.ssid,"Legacy");
   memcpy(out,&old,sizeof(old));header->length=sizeof(old);return ESP_OK;
 }
 assert(len==sizeof(spi_wifi_scan_detail_request_t) && capacity==sizeof(spi_wifi_scan_record_ex_t));
 spi_wifi_scan_record_ex_t record={.bssid={1,2,3,4,5,6},.channel=1,.authmode=3,.rssi=-40,.phy=SPI_WIFI_SCAN_PHY_WPS|SPI_WIFI_SCAN_PHY_AX,.pairwise_cipher=4,.group_cipher=4};
 strcpy((char*)record.ssid,"Network");
 if(mode==0 && starts==2) {record.ssid[0]=0;record.rssi=-60;}
 if(mode==0 && starts==3) {record.bssid[5]=7;record.ssid[0]=1;}
 if(mode==1) {record.bssid[4]=starts>>8;record.bssid[5]=starts;}
 if(mode==10) {record.bssid[5]=starts;strcpy((char*)record.ssid,starts==1?"Sandrinha":"sandrinha");}
 memcpy(out,&record,sizeof(record));header->length=sizeof(record);records++;
 if(mode==6)header->length--;
 return ESP_OK;
}
static void reset(int next_mode, int after) {
 mode=next_mode;starts=polls=records=0;now_us=0;stop_after=after;allocation_fails=false;
}
static wifi_live_scan_status_t status(void) {
 wifi_live_scan_status_t result;wifi_live_scan_get_status(&result);return result;
}
static void run(void) {assert(task_fn);task_fn(NULL);assert(!status().is_running);}
int main(void) {
 assert(sizeof(spi_wifi_scan_record_t)==42);
 assert(wifi_live_scan_resume()==ESP_ERR_INVALID_STATE);
 assert(wifi_live_scan_start(3)==ESP_ERR_INVALID_ARG);
 reset(9,2);assert(wifi_live_scan_start(SPI_WIFI_BAND_2G)==ESP_OK);run();
 wifi_ap_record_t legacy;assert(wifi_live_scan_get_record(0,&legacy)==ESP_OK);
 assert(legacy.pairwise_cipher==SPI_WIFI_SCAN_FIELD_UNKNOWN&&!legacy.wps);

 reset(10,4);assert(wifi_live_scan_start(SPI_WIFI_BAND_DUAL)==ESP_OK);run();
 assert(status().count==3);
 wifi_ap_record_t first,second,third;
 assert(wifi_live_scan_get_record(0,&first)==ESP_OK && !strcmp((char*)first.ssid,"Sandrinha"));
 assert(wifi_live_scan_get_record(1,&second)==ESP_OK && !strcmp((char*)second.ssid,"sandrinha"));
 assert(wifi_live_scan_get_record(2,&third)==ESP_OK && !strcmp((char*)third.ssid,"sandrinha"));
 assert(memcmp(second.bssid,third.bssid,sizeof(second.bssid))!=0);
 reset(0,4);
 assert(wifi_live_scan_start(SPI_WIFI_BAND_2G)==ESP_OK);
 assert(wifi_live_scan_start(SPI_WIFI_BAND_DUAL)==ESP_ERR_INVALID_STATE);
 run();assert(status().error==ESP_OK && status().count==2 && records==3);
 wifi_ap_record_t record;
 assert(wifi_live_scan_get_record(0,&record)==ESP_OK);
 assert(!strcmp((char*)record.ssid,"Network") && record.rssi==-60);
 assert(record.primary==1 && record.authmode==3);
 assert(record.wps && record.phy_11ax && record.pairwise_cipher==4 && record.group_cipher==4);
 wifi_live_scan_observation_t obs;
 assert(wifi_live_scan_get_observation(0,&obs)==ESP_OK);
 assert(obs.history_count==2 && obs.history_head==2 && obs.recent_rssi[0]==-40 && obs.recent_rssi[1]==-60);
 assert(obs.samples==2 && obs.rssi_min==-60 && obs.rssi_max==-40 && obs.rssi_sum==-100);
 assert(wifi_live_scan_get_record(1,&record)==ESP_OK && record.ssid[0]=='?');
 assert(wifi_live_scan_get_record(2,&record)==ESP_ERR_NOT_FOUND);
 assert(wifi_live_scan_get_record(0,NULL)==ESP_ERR_INVALID_ARG);
 assert(wifi_live_scan_get_observation(0,NULL)==ESP_ERR_INVALID_ARG);
 assert(wifi_live_scan_get_observation(2,&obs)==ESP_ERR_NOT_FOUND);
 assert(status().saved && status().sweeps==0);
 assert(wifi_live_scan_get_entry(0,&record,&obs)==ESP_OK && obs.samples==2 && record.rssi==-60);
 assert(obs.first_seen_ms==30 && obs.last_seen_ms==60);
 assert(wifi_live_scan_get_entry(0,NULL,&obs)==ESP_ERR_INVALID_ARG);
 assert(wifi_live_scan_get_entry(0,&record,NULL)==ESP_ERR_INVALID_ARG);
 assert(wifi_live_scan_get_entry(2,&record,&obs)==ESP_ERR_NOT_FOUND);
 // Resume retains records/statistics and repeats the interrupted channel.
 stop_after=starts+2;save_ok=false;
 assert(wifi_live_scan_resume()==ESP_OK && status().count==2);
 assert(wifi_live_scan_resume()==ESP_ERR_INVALID_STATE);
 run();assert(status().count==2 && !status().saved && last_slot==4);
 assert(wifi_live_scan_get_entry(0,&record,&obs)==ESP_OK && obs.samples==3 && obs.first_seen_ms==30 && obs.last_seen_ms>60);
 save_ok=true;
 // Ring wrap retains exactly the latest 16 observations, in chronological order.
 for(int n=0;n<20;n++){record.rssi=-90+n;merge_record(&record);}
 assert(wifi_live_scan_get_entry(0,&record,&obs)==ESP_OK && obs.history_count==16);
 assert(obs.recent_rssi[obs.history_head]==-86);
 assert(obs.recent_rssi[(obs.history_head+15)%16]==-71);
 // Immediate Back starts no RPC and does not retain the previous session's results.
 reset(0,0);assert(wifi_live_scan_start(0)==ESP_OK);wifi_live_scan_stop();run();
 assert(starts==0 && status().count==0);
 // Stop during an in-flight channel drains completion and prevents the next channel.
 reset(2,0);assert(wifi_live_scan_start(0)==ESP_OK);run();assert(starts==1 && polls==3);
 // 5 GHz begins at its own bitmap; 2.4 GHz wraps without entering 5 GHz.
 reset(0,2);assert(wifi_live_scan_start(SPI_WIFI_BAND_5G)==ESP_OK);run();
 assert(first_slot==SPI_WIFI_SCAN_2G_SLOTS);
 reset(0,15);assert(wifi_live_scan_start(SPI_WIFI_BAND_2G)==ESP_OK);run();assert(last_slot==0 && status().sweeps==1);
 // Bounded cache retains existing entries on overflow and publishes the limit.
 reset(1,131);assert(wifi_live_scan_start(0)==ESP_OK);run();
 assert(status().count==WIFI_LIVE_SCAN_MAX_APS && status().is_full);
 for(int failure=3;failure<=8;failure++) {
   reset(failure,0);assert(wifi_live_scan_start(0)==ESP_OK);run();
   assert(status().error!=ESP_OK && starts==1 && status().count==0);
 }
 reset(0,0);allocation_fails=true;
 assert(wifi_live_scan_start(0)==ESP_ERR_NO_MEM && !status().is_running);
 puts("live scan: deduplication, samples, bands, cancel/drain, overflow, failures, re-entry passed");
}
"""
C5_TEST = r"""
#include "fakes.h"
#define SCAN_MUTEX_TIMEOUT_MS 1000
#define SCAN_STEP_DWELL_MS 120
#define WIFI_BAND_MODE_AUTO 0
#define WIFI_SCAN_TYPE_ACTIVE 0
#define WIFI_SCAN_TYPE_PASSIVE 1
#define pdTRUE 1
typedef int wifi_band_mode_t;
typedef struct {
 uint8_t channel;
 bool show_hidden;
 int scan_type;
 struct { struct { uint32_t min, max; } active; uint32_t passive; } scan_time;
 struct { uint16_t ghz_2_channels; uint32_t ghz_5_channels; } channel_bitmap;
} wifi_scan_config_t;
static void *s_mutex=(void*)1;
static bool s_promiscuous_active, s_is_active=true;
static void *s_hopper_task_handle;
static uint16_t s_stored_ap_count;
static wifi_ap_record_t s_stored_aps[WIFI_SCAN_LIST_SIZE];
static bool mutex_allowed=true;
static int releases, band=2, driver_error, result_error, band_sets, fail_band_call;
static bool fail_start;
static wifi_scan_config_t observed;
static int xSemaphoreTake(void *m, int timeout) { (void)m;(void)timeout;return mutex_allowed; }
static void xSemaphoreGive(void *m) { assert(m);releases++; }
static void wifi_service_start(void) { s_is_active=!fail_start; }
static int esp_wifi_get_band_mode(int *out) { *out=band;return ESP_OK; }
static int esp_wifi_set_band_mode(int value) {
 if(++band_sets==fail_band_call)return ESP_ERR_INVALID_STATE;
 band=value;return ESP_OK;
}
static int esp_wifi_scan_start(const wifi_scan_config_t *config, bool block) {
 assert(block && band==WIFI_BAND_MODE_AUTO); observed=*config; return driver_error;
}
static int esp_wifi_scan_get_ap_records(uint16_t *count, wifi_ap_record_t *records) {
 assert(*count==WIFI_SCAN_LIST_SIZE && records==s_stored_aps);
 *count=2;return result_error;
}
static void esp_wifi_clear_ap_list(void) {}
/*PRODUCTION*/
int main(void) {
 assert(wifi_service_scan_step(0)==ESP_OK && band==2 && releases==1);
 assert(s_stored_ap_count==2 && observed.scan_type==WIFI_SCAN_TYPE_ACTIVE);
 assert(observed.show_hidden && observed.channel==1 && observed.scan_time.active.max==120);
 assert(observed.channel_bitmap.ghz_2_channels==0 && observed.channel_bitmap.ghz_5_channels==0);
 assert(wifi_service_scan_step(14)==ESP_OK && band==2);
 assert(observed.scan_type==WIFI_SCAN_TYPE_ACTIVE && observed.scan_time.active.max==120);
 assert(observed.channel==36);
 assert(observed.channel_bitmap.ghz_2_channels==0 && observed.channel_bitmap.ghz_5_channels==0);
 assert(wifi_service_scan_step(41)==ESP_OK && observed.channel==177);
 const uint8_t expected[]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,36,40,44,48,52,56,60,64,
  100,104,108,112,116,120,124,128,132,136,140,144,149,153,157,161,165,169,173,177};
 for(unsigned i=0;i<sizeof(expected);++i){
  assert(wifi_service_scan_step(i)==ESP_OK && observed.channel==expected[i]);
  assert(observed.scan_type==((expected[i]>=52&&expected[i]<=144)?WIFI_SCAN_TYPE_PASSIVE:WIFI_SCAN_TYPE_ACTIVE));
 }
 assert(wifi_service_scan_step(35)==ESP_OK && observed.channel==153);
 assert(observed.scan_type==WIFI_SCAN_TYPE_ACTIVE && observed.scan_time.active.max==120);
 band=WIFI_BAND_MODE_AUTO;int before=band_sets;
 assert(wifi_service_scan_step(0)==ESP_OK && band_sets==before);
 band=2;
 assert(wifi_service_scan_step(42)==ESP_ERR_INVALID_ARG);
 driver_error=ESP_ERR_TIMEOUT;
 assert(wifi_service_scan_step(0)==ESP_ERR_TIMEOUT && band==2 && s_stored_ap_count==0);
 driver_error=0;result_error=ESP_ERR_INVALID_STATE;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE && s_stored_ap_count==0);
 result_error=0;
 fail_band_call=band_sets+1;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE && s_stored_ap_count==0 && band==2);
 fail_band_call=band_sets+2;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE && band==WIFI_BAND_MODE_AUTO && s_stored_ap_count==0);
 fail_band_call=0;band=2;
 s_is_active=false;fail_start=true;
 before=band_sets;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE && band_sets==before);
 fail_start=false;
 assert(wifi_service_scan_step(0)==ESP_OK && s_is_active);
 s_promiscuous_active=true;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE && band==2);
 s_promiscuous_active=false;s_hopper_task_handle=(void*)1;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE);
 s_hopper_task_handle=NULL;mutex_allowed=false;
 assert(wifi_service_scan_step(0)==ESP_ERR_TIMEOUT);
 s_mutex=NULL;
 assert(wifi_service_scan_step(0)==ESP_ERR_INVALID_STATE);
}
"""

with tempfile.TemporaryDirectory(prefix="hb-wifi-live-") as temp:
    path = Path(temp)
    (path / "freertos").mkdir()
    (path / "fakes.h").write_text(NOTICE + COMMON)
    for name in ("esp_err.h", "wifi_service.h", "esp_attr.h", "esp_log.h", "esp_timer.h",
                 "freertos/FreeRTOS.h", "freertos/task.h", "spi_bridge.h", "sys_prio.h", "ap_scanner.h"):
        (path / name).write_text(NOTICE + '#include "fakes.h"\n')
    (path / "esp_rom_crc.h").write_text(NOTICE + """#include <stdint.h>
static inline uint16_t esp_rom_crc16_le(uint16_t crc, const uint8_t *p, uint32_t n) {
 (void)p;(void)n;return crc;
}
""")
    (path / "test.c").write_text(NOTICE + TEST)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=" + SANITIZERS, "-g", "-I" + str(path),
                    "-I" + str(SOURCE), "-I" + str(SOURCE / "include"),
                    "-I" + str(ROOT / "firmware_p4/components/Service/spi_bridge/include"),
                    str(path / "test.c"), "-o", str(path / "test")], check=True, timeout=60)
    subprocess.run([str(path / "test")], check=True, timeout=60)

    c5_source = (ROOT / "firmware_c5/components/Service/wifi/wifi_service.c").read_text()
    start = c5_source.index("esp_err_t wifi_service_scan_step(")
    end = c5_source.index("uint16_t wifi_service_get_ap_count", start)
    channels_start = c5_source.index("static const uint8_t s_scan_channels[]")
    channels_end = c5_source.index("void wifi_service_init(", channels_start)
    scan_defines = "\n".join(line for line in c5_source.splitlines() if line.startswith("#define SCAN_DFS_"))
    production = scan_defines + "\n" + c5_source[channels_start:channels_end] + c5_source[start:end]
    (path / "c5_test.c").write_text(NOTICE + C5_TEST.replace("/*PRODUCTION*/", production))
    subprocess.run(["cc", "-std=c11", "-fsanitize=" + SANITIZERS, "-g",
                    "-I" + str(path),
                    "-I" + str(ROOT / "firmware_c5/components/Service/spi_bridge/include"),
                    str(path / "c5_test.c"), "-o", str(path / "c5_test")], check=True, timeout=60)
    subprocess.run([str(path / "c5_test")], check=True, timeout=60)
    print("C5 channel scans: all 42 channels, active non-DFS/passive DFS, channel 153, no bypass bitmap, band/start failures and restore passed")

    dispatcher = (ROOT / "firmware_c5/components/Service/spi_bridge/wifi_dispatcher.c").read_text()
    worker_start = dispatcher.index("static void scan_step_worker(void)")
    worker_end = dispatcher.index("// Port scan", worker_start)
    case_start = dispatcher.index("    case SPI_ID_WIFI_SCAN_STEP_RECORD:")
    case_end = dispatcher.index("    case SPI_ID_WIFI_QUICK_START:", case_start)
    metadata_test = r"""
#include "fakes.h"
#include <stdatomic.h>
static struct {spi_wifi_scan_record_ex_t steps[WIFI_SCAN_LIST_SIZE];} storage;
static __typeof__(storage) *s_scan_storage=&storage;
static atomic_bool s_step_busy;
static uint8_t s_step_slot;
static spi_wifi_scan_step_status_t s_step_status;
static wifi_ap_record_t ap;
static int wifi_service_scan_step(uint8_t slot){(void)slot;return ESP_OK;}
static uint16_t wifi_service_get_ap_count(void){return 1;}
static const wifi_ap_record_t *wifi_service_get_ap_record(uint16_t i){assert(i==0);return &ap;}
/*WORKER*/
static spi_status_t handle(const uint8_t *payload,uint8_t len,uint8_t *out_resp_payload,uint8_t *out_resp_len){
 switch(SPI_ID_WIFI_SCAN_STEP_RECORD){
 /*CASE*/
 default:return SPI_STATUS_INVALID_ARG;
 }
}
int main(void){
 ap=(wifi_ap_record_t){.authmode=6,.primary=36,.rssi=-55,.wps=true,.phy_11ax=true,.phy_11ac=true,.phy_11a=true,.pairwise_cipher=4,.group_cipher=4};
 strcpy((char*)ap.ssid,"WPA3 network");memcpy(ap.bssid,"ABCDEF",6);memcpy(ap.country.cc,"US",3);
 scan_step_worker();assert(s_step_status.count==1&&!atomic_load(&s_step_busy));
 uint8_t out[sizeof(spi_wifi_scan_record_ex_t)],length=0;uint16_t index=0;
 assert(handle((uint8_t*)&index,sizeof(index),out,&length)==SPI_STATUS_OK&&length==sizeof(spi_wifi_scan_record_t));
 spi_wifi_scan_record_t compact;memcpy(&compact,out,sizeof(compact));assert(compact.authmode==6&&!strcmp((char*)compact.ssid,"WPA3 network"));
 spi_wifi_scan_detail_request_t request={.index=0,.version=SPI_WIFI_SCAN_DETAIL_VERSION};
 assert(handle((uint8_t*)&request,sizeof(request),out,&length)==SPI_STATUS_OK&&length==sizeof(spi_wifi_scan_record_ex_t));
 spi_wifi_scan_record_ex_t detail;memcpy(&detail,out,sizeof(detail));assert(detail.phy==(SPI_WIFI_SCAN_PHY_WPS|SPI_WIFI_SCAN_PHY_AX|SPI_WIFI_SCAN_PHY_AC|SPI_WIFI_SCAN_PHY_A));
 assert(detail.pairwise_cipher==4&&detail.group_cipher==4&&!memcmp(detail.country,"US",3));
 request.version++;assert(handle((uint8_t*)&request,sizeof(request),out,&length)==SPI_STATUS_INVALID_ARG);
 request.version--;request.index=1;assert(handle((uint8_t*)&request,sizeof(request),out,&length)==SPI_STATUS_INVALID_ARG);
 request.index=0;atomic_store(&s_step_busy,true);assert(handle((uint8_t*)&request,sizeof(request),out,&length)==SPI_STATUS_BUSY);
}
"""
    (path / "metadata_test.c").write_text(NOTICE + metadata_test.replace("/*WORKER*/", dispatcher[worker_start:worker_end]).replace("/*CASE*/", dispatcher[case_start:case_end]))
    subprocess.run(["cc", "-std=gnu11", "-fsanitize=" + SANITIZERS, "-g", "-I" + str(path),
                    "-I" + str(ROOT / "firmware_c5/components/Service/spi_bridge/include"),
                    str(path / "metadata_test.c"), "-o", str(path / "metadata_test")], check=True, timeout=60)
    subprocess.run([str(path / "metadata_test")], check=True, timeout=60)
    print("C5 metadata: WPS/PHY/ciphers/country, legacy response, extended request and malformed/busy guards passed")
