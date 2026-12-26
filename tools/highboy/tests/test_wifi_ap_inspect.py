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

"""Exercise the production selected-AP service with synthetic frames and fault injection."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
SERVICE=ROOT/'firmware_p4/components/Service/wifi'
WIFI=ROOT/'firmware_p4/components/Applications/wifi'
NOTICE=(SERVICE/'wifi_ap_inspect.c').read_text().split('#include',1)[0]
FAKES = r'''
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_TIMEOUT 0x107
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define EXT_RAM_BSS_ATTR
#define portMUX_INITIALIZER_UNLOCKED 0
typedef int portMUX_TYPE;
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define TOS_PATH_WIFI "/test/wifi"
typedef struct {uint8_t ssid[33],bssid[6],primary;int8_t rssi;uint8_t authmode;} wifi_ap_record_t;
static int64_t now_us;
static bool allocation_fails,scan_running,observer_fails,stats_fails,mounted=true;
static int starts,stops,delays,stop_after,scan_drains_after,removed,closes,error_led,info_led;
static int write_error,flush_error,close_error,mkdir_error;
static bool open_fails;
static void (*task_fn)(void *);
void wifi_ap_inspect_stop(void);
static int64_t esp_timer_get_time(void){return now_us;}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char*name,int stack,void*arg,int priority,void*handle,int core){
 (void)name;(void)stack;(void)arg;(void)handle;assert(priority==SYS_PRIO_SERVICE_LO&&core==SYS_CORE_RADIO);task_fn=fn;return !allocation_fails;
}
static void vTaskDelete(void*p){assert(!p);}
static void vTaskDelay(int ms){now_us+=ms*1000;delays++;if(stop_after&&delays>=stop_after)wifi_ap_inspect_stop();if(scan_drains_after&&delays>=scan_drains_after)scan_running=false;}
static void led_signal_info(void){info_led++;}
static void led_signal_error(void){error_led++;}
static const char *esp_err_to_name(int error){(void)error;return "error";}
static bool vfs_sdcard_is_mounted(void){return mounted;}
static int storage_mkdir_recursive(const char *p){assert(p);return mkdir_error;}
typedef void *storage_stream_t;
static char saved_json[1024],saved_path[160];
static storage_stream_t storage_stream_open(const char *p,const char *mode){assert(strcmp(mode,"wb")==0);snprintf(saved_path,sizeof(saved_path),"%s",p);return open_fails?NULL:(void*)1;}
static int storage_stream_write(storage_stream_t s,const void *data,size_t n){assert(s&&n<sizeof(saved_json));memcpy(saved_json,data,n);saved_json[n]=0;return write_error;}
static int storage_stream_flush(storage_stream_t s){assert(s);return flush_error;}
static int storage_stream_close(storage_stream_t s){assert(s);closes++;return close_error;}
static int fake_remove(const char*p){assert(p);removed++;return 0;}
#define remove fake_remove
typedef void(*wifi_sniffer_cb_t)(const uint8_t*,uint16_t,int8_t,uint8_t);
typedef struct {int dummy;} wifi_sniffer_stats_t;
static bool wifi_sniffer_start_observer(uint8_t channel,wifi_sniffer_cb_t cb){assert(channel==6&&cb);assert(!scan_running);starts++;return !observer_fails;}
static void wifi_sniffer_stop(void){stops++;}
static bool wifi_sniffer_get_stats(wifi_sniffer_stats_t*out){assert(out);return !stats_fails;}
'''
TEST = r'''
#include "wifi_ap_inspect.c"
void wifi_live_scan_get_status(wifi_live_scan_status_t *s){*s=(wifi_live_scan_status_t){.is_running=scan_running};}
static wifi_ap_record_t ap={.ssid="Lab",.bssid={2,4,6,8,10,12},.primary=6};
static void clear(void){allocation_fails=scan_running=observer_fails=stats_fails=open_fails=false; mounted=true; stop_after=delays=scan_drains_after=write_error=flush_error=close_error=mkdir_error=0;}
static void frame(uint8_t f[24],uint8_t type,uint8_t ds){memset(f,0,24);f[0]=type;f[1]=ds;memcpy(f+4,ap.bssid,6);memcpy(f+10,ap.bssid,6);memcpy(f+16,ap.bssid,6);}
static void test_client_signal_history(void){
 clear();now_us=0;ap.rssi=-25;
 assert(wifi_ap_inspect_start(&ap)==ESP_OK);atomic_store(&s_accept_frames,true);
 wifi_ap_inspect_snapshot_t before,after;
 wifi_ap_inspect_snapshot(&before);
 assert(!before.has_signal&&before.signal.samples==0&&before.signal.history_count==0&&before.client_count==0);
 // An AP discovery level is not a fresh observer sample. Every truncated header is rejected.
 uint8_t f[24];frame(f,0x08,1);f[10]=4;
 for(unsigned len=0;len<sizeof(f);len++)on_frame(f,len,-71,6);
 on_frame(NULL,24,-71,6);on_frame(f,24,-71,11);
 f[4]++;on_frame(f,24,-71,6);f[4]--;
 f[0]|=1;on_frame(f,24,-71,6);f[0]&=~3;
 frame(f,0x04,0);on_frame(f,24,-71,6);
 frame(f,0x08,3);on_frame(f,24,-71,6);
 wifi_ap_inspect_snapshot(&after);assert(memcmp(&before,&after,sizeof(before))==0);
 // Downlink discovers a station, but has no station RSSI or signal timestamp/history.
 frame(f,0x08,2);f[4]=4;on_frame(f,24,-40,6);
 wifi_ap_inspect_client_t *client=&s_snapshot.clients[0];
 assert(s_snapshot.client_count==1&&!client->has_rssi&&client->signal.samples==0&&client->signal.history_count==0);
 // A first valid uplink at time zero must still count as a real sample.
 frame(f,0x08,1);f[10]=4;on_frame(f,24,-71,6);
 assert(client->has_rssi&&client->rssi==-71&&client->signal.samples==1);
 assert(client->signal.first_seen_ms==0&&client->signal.last_seen_ms==0&&client->signal.recent_rssi[0]==-71);
 wifi_live_scan_observation_t measured=client->signal;
 // Downlink sightings may continue while the client's last transmitted RSSI gets old.
 now_us=10000000;frame(f,0x08,2);f[4]=4;on_frame(f,24,-35,6);
 assert(client->last_seen_ms==10000&&client->rssi==-71&&client->frames==3);
 assert(memcmp(&measured,&client->signal,sizeof(measured))==0);
 assert((uint32_t)(millis()-client->signal.last_seen_ms)==10000);
 assert(s_snapshot.ap.rssi==-35&&s_snapshot.signal.last_seen_ms==10000);
 // A new uplink refreshes this client's timestamp and leaves the AP measurement alone.
 now_us=11000000;frame(f,0x08,1);f[10]=4;on_frame(f,24,-60,6);
 assert(client->signal.samples==2&&client->signal.rssi_sum==-131&&client->signal.last_seen_ms==11000);
 assert(client->signal.rssi_min==-71&&client->signal.rssi_max==-60&&s_snapshot.ap.rssi==-35);
 wifi_ap_inspect_snapshot(&before);wifi_ap_inspect_snapshot(&after);
 assert(memcmp(&before,&after,sizeof(before))==0&&after.clients[0].signal.samples==2);
 // History retains the most recent sixteen transmitted observations in ring order.
 for(int i=0;i<20;i++){now_us+=1000;on_frame(f,24,-80+i,6);}
 assert(client->signal.samples==22&&client->signal.history_count==WIFI_LIVE_SCAN_HISTORY_COUNT);
 assert(client->signal.rssi_min==-80&&client->signal.rssi_max==-60&&client->rssi==-61);
 for(unsigned i=0;i<WIFI_LIVE_SCAN_HISTORY_COUNT;i++){
  unsigned at=(client->signal.history_head+i)%WIFI_LIVE_SCAN_HISTORY_COUNT;
  assert(client->signal.recent_rssi[at]==-76+(int)i);
 }
 // Counter saturation must not overflow the average accumulator or stop fresh history.
 client->signal.samples=UINT16_MAX;client->signal.rssi_sum=-60*(int32_t)UINT16_MAX;
 uint8_t head=client->signal.history_head;now_us+=1000;on_frame(f,24,-55,6);
 assert(client->signal.samples==UINT16_MAX&&client->signal.rssi_sum==-60*(int32_t)UINT16_MAX);
 assert(client->signal.history_head==(head+1)%WIFI_LIVE_SCAN_HISTORY_COUNT&&client->signal.recent_rssi[head]==-55);
 assert(client->signal.last_seen_ms==millis()&&client->rssi==-55&&client->signal.rssi_max==-55);
 wifi_ap_inspect_stop();wifi_ap_inspect_snapshot(&before);
 now_us+=1000;on_frame(f,24,-20,6);wifi_ap_inspect_snapshot(&after);
 assert(memcmp(&before,&after,sizeof(before))==0&&after.is_busy);
 task_fn(NULL);assert(!wifi_ap_inspect_is_busy());
 // Restart clears client histories and does not reinterpret the old scan RSSI as a sample.
 assert(wifi_ap_inspect_start(&ap)==ESP_OK);wifi_ap_inspect_snapshot(&after);
 assert(!after.has_signal&&after.signal.samples==0&&after.client_count==0);
 wifi_ap_inspect_stop();task_fn(NULL);
}
static void test_locator_signal_read(void){
 clear();now_us=0;assert(wifi_ap_inspect_start(&ap)==ESP_OK);atomic_store(&s_accept_frames,true);
 wifi_signal_reading_t measured;
 uint8_t f[24],client_mac[6],foreign[6]={8,7,6,5,4,3};
 assert(!wifi_ap_inspect_signal_read(ap.bssid,&measured));
 assert(!measured.valid&&!measured.stable&&measured.age_ms==UINT32_MAX&&measured.sample_count==0);
 // Time zero is a real observation. Only AP beacons/probe responses feed the locator.
 frame(f,0x80,0);on_frame(f,24,-71,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured));
 assert(measured.rssi==-71&&measured.raw_rssi==-71&&measured.age_ms==0&&measured.sample_count==1);
 now_us=100000;frame(f,0x08,2);on_frame(f,24,-4,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured));
 assert(measured.rssi==-71&&measured.age_ms==100&&measured.sample_count==1&&s_snapshot.ap.rssi==-4);
 now_us=200000;frame(f,0x10,0);on_frame(f,24,-3,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured));
 assert(measured.rssi==-71&&measured.age_ms==200&&measured.sample_count==1&&s_snapshot.ap.rssi==-3);
 now_us=300000;frame(f,0x50,0);on_frame(f,24,-68,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured)&&measured.sample_count==2&&!measured.stable);
 now_us=400000;frame(f,0x80,0);on_frame(f,24,-69,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured)&&measured.sample_count==3&&measured.stable&&measured.rssi==-69);
 // A matching BSSID is insufficient when the transmitter is not the selected AP.
 now_us=450000;f[10]=4;on_frame(f,24,-2,6);
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured)&&measured.raw_rssi==-69&&measured.age_ms==50);
 assert(!wifi_ap_inspect_signal_read(foreign,&measured)&&!measured.valid&&!measured.stable&&measured.sample_count==0);
 assert(!wifi_ap_inspect_signal_read(NULL,&measured)&&!measured.valid);
 assert(!wifi_ap_inspect_signal_read(ap.bssid,NULL));
 // Downlink sees a client but cannot supply any sample from that transmitter.
 now_us=500000;frame(f,0x08,2);f[4]=4;memcpy(client_mac,f+4,6);on_frame(f,24,-17,6);
 assert(!wifi_ap_inspect_signal_read(client_mac,&measured)&&measured.sample_count==0&&measured.age_ms==UINT32_MAX);
 frame(f,0x08,1);memcpy(f+10,client_mac,6);
 now_us=600000;on_frame(f,24,-60,6);
 now_us=800000;on_frame(f,24,-59,6);
 now_us=1000000;on_frame(f,24,-61,6);
 assert(wifi_ap_inspect_signal_read(client_mac,&measured)&&measured.stable&&measured.rssi==-60&&measured.raw_rssi==-61);
 // Frequent AP data/downlink never keeps either locator measurement falsely fresh.
 now_us=3500000;frame(f,0x08,2);memcpy(f+4,client_mac,6);on_frame(f,24,-4,6);
 assert(!wifi_ap_inspect_signal_read(ap.bssid,&measured)&&!measured.valid&&!measured.stable&&measured.age_ms==3100&&measured.rssi==-69);
 assert(s_snapshot.ap.rssi==-4&&s_snapshot.signal.last_seen_ms==3500);
 now_us=5000000;on_frame(f,24,-17,6);
 assert(!wifi_ap_inspect_signal_read(client_mac,&measured)&&!measured.valid&&!measured.stable&&measured.age_ms==4000&&measured.rssi==-60);
 assert(s_snapshot.clients[0].last_seen_ms==5000&&s_snapshot.clients[0].signal.last_seen_ms==1000);
 wifi_ap_inspect_stop();task_fn(NULL);
 assert(wifi_ap_inspect_start(&ap)==ESP_OK);
 assert(!wifi_ap_inspect_signal_read(ap.bssid,&measured)&&measured.sample_count==0&&measured.age_ms==UINT32_MAX);
 assert(!wifi_ap_inspect_signal_read(client_mac,&measured)&&measured.sample_count==0);
 atomic_store(&s_accept_frames,true);
 // Natural millisecond wrap preserves time ordering and sample age.
 frame(f,0x80,0);
 now_us=((int64_t)UINT32_MAX-200)*1000;on_frame(f,24,-17,6);
 now_us=((int64_t)UINT32_MAX-100)*1000;on_frame(f,24,-16,6);
 now_us=((int64_t)UINT32_MAX+11)*1000;on_frame(f,24,-18,6);
 now_us=((int64_t)UINT32_MAX+21)*1000;
 assert(wifi_ap_inspect_signal_read(ap.bssid,&measured)&&measured.age_ms==10&&measured.stable&&measured.rssi==-17);
 wifi_ap_inspect_stop();task_fn(NULL);
}
int main(void){
 clear();assert(wifi_ap_inspect_start(NULL)==ESP_ERR_INVALID_ARG);
 allocation_fails=true;assert(wifi_ap_inspect_start(&ap)==ESP_ERR_NO_MEM);assert(!wifi_ap_inspect_is_busy());clear();
 // Cancellation before and during the discovery drain cannot start a new radio session.
 assert(wifi_ap_inspect_start(&ap)==0);assert(wifi_ap_inspect_start(&ap)==ESP_ERR_INVALID_STATE);wifi_ap_inspect_stop();task_fn(NULL);assert(starts==0&&!wifi_ap_inspect_is_busy());
 scan_running=true;stop_after=2;assert(wifi_ap_inspect_start(&ap)==0);task_fn(NULL);assert(starts==0&&!wifi_ap_inspect_is_busy());clear();
 scan_running=true;assert(wifi_ap_inspect_start(&ap)==0);task_fn(NULL);assert(s_snapshot.error==ESP_ERR_TIMEOUT&&starts==0);clear();
 scan_running=true;scan_drains_after=2;stop_after=5;assert(wifi_ap_inspect_start(&ap)==0);task_fn(NULL);assert(starts==1&&stops==1&&!wifi_ap_inspect_is_busy());clear();
 observer_fails=true;assert(wifi_ap_inspect_start(&ap)==0);task_fn(NULL);assert(s_snapshot.error==ESP_FAIL&&stops==1);clear();
 stats_fails=true;assert(wifi_ap_inspect_start(&ap)==0);task_fn(NULL);assert(s_snapshot.error==ESP_FAIL&&stops==2);clear();
 // Inject actual 802.11 headers: foreign AP/channel, truncation and WDS are ignored.
 assert(wifi_ap_inspect_start(&ap)==0);atomic_store(&s_accept_frames,true);
 uint8_t f[24];frame(f,0x80,0);on_frame(f,23,-40,6);on_frame(f,24,-40,1);f[16]++;on_frame(f,24,-40,6);assert(s_snapshot.frames==0);
 frame(f,0x80,0);f[0]|=1;on_frame(f,24,-40,6);assert(s_snapshot.frames==0);f[0]&=~3;
 on_frame(f,24,-40,6);assert(s_snapshot.frames==1&&s_snapshot.has_signal&&s_snapshot.ap.rssi==-40&&s_snapshot.signal.samples==1);
 // Uplink RSSI is the client's; downlink RSSI is the AP's. No invented client level.
 frame(f,0x08,1);f[10]=4;on_frame(f,24,-71,6);assert(s_snapshot.client_count==1&&s_snapshot.clients[0].rssi==-71&&s_snapshot.ap.rssi==-40);
 frame(f,0x08,2);f[4]=6;on_frame(f,24,-50,6);assert(s_snapshot.client_count==2&&!s_snapshot.clients[1].has_rssi&&s_snapshot.ap.rssi==-50);
 f[4]=0xff;on_frame(f,24,-50,6);assert(s_snapshot.client_count==2);
 frame(f,0x08,3);on_frame(f,24,-50,6);assert(s_snapshot.frames==4);
 for(int i=0;i<40;i++){frame(f,0x08,1);f[10]=4;f[15]=i;on_frame(f,24,-60,6);}assert(s_snapshot.client_count==WIFI_AP_INSPECT_CLIENTS);
 for(int i=0;i<40;i++){frame(f,0x80,0);on_frame(f,24,-90+i,6);}assert(s_snapshot.signal.history_count==16&&s_snapshot.signal.rssi_min==-90&&s_snapshot.signal.rssi_max==-40);
 wifi_ap_inspect_snapshot_t copy;wifi_ap_inspect_snapshot(&copy);assert(copy.client_count==32&&copy.is_busy);
 wifi_ap_inspect_stop();uint32_t count=s_snapshot.frames;on_frame(f,24,-30,6);assert(s_snapshot.frames==count);task_fn(NULL);assert(!wifi_ap_inspect_is_busy());
 test_client_signal_history();
 test_locator_signal_read();
 // Only successful write+flush+close reports Saved. All partial files are removed.
 wifi_live_scan_observation_t sig={.samples=10,.rssi_min=-60,.rssi_max=-40};
 memcpy(ap.ssid,"Quote\"slash\\tab\t",17);
 assert(wifi_ap_inspect_save(&ap,&sig)==0);task_fn(NULL);assert(s_snapshot.is_saved&&s_snapshot.error==0&&strstr(saved_json,"Quote\\\"slash\\\\tab\\u0009"));
 assert(strstr(saved_path,"ap_020406080A0C_"));
 for(int mode=0;mode<6;mode++){clear();int old_removed=removed,old_closes=closes;
  if(mode==0)mounted=false;if(mode==1)open_fails=true;if(mode==2)write_error=ESP_FAIL;if(mode==3)flush_error=ESP_FAIL;if(mode==4)close_error=ESP_FAIL;if(mode==5)mkdir_error=ESP_FAIL;
  assert(wifi_ap_inspect_save(&ap,&sig)==0);task_fn(NULL);assert(!s_snapshot.is_saved&&s_snapshot.error!=0&&!wifi_ap_inspect_is_busy());
  if(mode>=2&&mode<=4)assert(removed==old_removed+1&&closes==old_closes+1);
 }
 puts("PASS: AP identity, beacon/probe-only locator with raw dashboard preserved, uplink-only client history/tracker, foreign target, zero timestamp/stale/reset/wrap, history/counter bounds, drain/cancel, failed start/link, SD errors and JSON escaping");
}
'''
with tempfile.TemporaryDirectory(prefix="wifi-ap-") as tmp:
    work=Path(tmp)
    (work/'fakes.h').write_text(NOTICE+FAKES)
    for name in ('esp_attr.h','esp_err.h','esp_log.h','esp_timer.h','freertos/FreeRTOS.h','freertos/task.h','wifi_service.h','spi_protocol.h','led_control.h','storage_mkdir.h','storage_stream.h','sys_prio.h','tos_storage_paths.h','vfs_sdcard.h','wifi_sniffer.h'):
        path=work/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text(NOTICE+'#include "fakes.h"\n')
    source=work/'test.c';source.write_text(NOTICE+'#include "fakes.h"\n'+TEST)
    binary=work/'test'
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=undefined,bounds','-fno-sanitize-recover=all','-I'+str(work),'-I'+str(SERVICE),'-I'+str(SERVICE/'include'),'-I'+str(WIFI/'include'),str(source),str(SERVICE/'wifi_signal_tracker.c'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
