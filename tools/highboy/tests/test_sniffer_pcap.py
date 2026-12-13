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

"""Inject PCAP open, write, flush and close failures into production functions."""
from pathlib import Path
import re
import os
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
s=(ROOT/"firmware_p4/components/Applications/wifi/wifi_sniffer.c").read_text()
def function(name):
    match=list(re.finditer(r"(?:static )?(?:void|bool|esp_err_t|size_t) " + name + r"\([^;]+?\) \{",s,re.S))[-1]
    end=match.end();depth=1
    while depth:
        depth += (s[end]=="{")-(s[end]=="}")
        end+=1
    return s[match.start():end]
fakes=r"""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdatomic.h>
#include <sys/time.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE -2
#define ESP_ERR_INVALID_ARG -3
typedef struct {bool running;int error;size_t bytes;char path[256];} wifi_sniffer_capture_status_t;
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define portMAX_DELAY 0
#define WIFI_SNIFFER_PATH_MAX 256
#define WIFI_SNIFFER_PCAP_SNAPLEN 65535
#define WIFI_SNIFFER_OBSERVER_ACK_MS 100
#define WIFI_SNIFFER_START_BYTES 4
#define WIFI_SNIFFER_PRESERVE_START_BYTES 5
#define PCAP_MAGIC_NUMBER 0xa1b2c3d4
#define PCAP_VERSION_MAJOR 2
#define PCAP_VERSION_MINOR 4
#define PCAP_LINK_TYPE_802_11_RADIOTAP 127
#define RADIOTAP_PRESENT_FLAGS 2
#define RADIOTAP_PRESENT_CHANNEL 8
#define RADIOTAP_PRESENT_DBM 32
#define RADIOTAP_F_FCS 16
#define RADIOTAP_CHAN_2GHZ 128
#define RADIOTAP_CHAN_5GHZ 256
struct stream {size_t bytes;};
typedef struct stream *storage_stream_t;
static struct stream stream;
static storage_stream_t s_capture_stream;
static int s_capture_mutex_storage;
static void *s_capture_mutex;
static esp_err_t s_capture_error;
static size_t s_capture_closed_bytes;
static atomic_uint s_session_id=1;
static uint32_t spi_session_callback_id(void) {return 1;}
static atomic_bool s_is_ap_capture;
static int wifi_capture_queue_push(const uint8_t *p,size_t n) {(void)p;(void)n;return ESP_OK;}
static int queue_error;
static int wifi_capture_queue_stop(void) {return queue_error;}
static void wifi_ap_capture_stop(void) {}
static size_t ap_bytes;
static size_t wifi_ap_capture_bytes(void) {return ap_bytes;}
static char s_capture_path[256];
typedef void (*wifi_sniffer_cb_t)(const uint8_t *,uint16_t,int8_t,uint8_t);
static _Atomic(wifi_sniffer_cb_t) s_stream_cb;
static int fail_write, writes, flush_error,close_error,closes;
static bool fail_open;
static int opens,session_starts,session_stops,ack_settings;
static bool ack_fails,expect_preserve,fail_session;
#define SPI_SESSION_INVALID_ID 0
#define SPI_ID_WIFI_APP_SNIFFER 1
#define SPI_WIFI_SNIFFER_FRAME_MAX 2048
#define WIFI_ANALYSIS_BAND_5G 2
#define WIFI_SNIFFER_TYPE_RAW 0
#define WIFI_SNIFFER_TYPE_EAPOL 1
#define WIFI_SNIFFER_TYPE_PMKID 2
#define WIFI_SNIFFER_TYPE_COUNT 3
#define TOS_PATH_WIFI_LOOT_HS "hs"
typedef unsigned res_handle_t;
#define RES_HANDLE_NONE 0
static bool resource_handle_valid(res_handle_t lease){return lease==7;}
static unsigned borrowed_starts;
typedef int wifi_sniffer_type_t;
typedef int wifi_analysis_band_t;
static int s_cached_stats;
static void session_stream_cb(void){}
static void session_lost_cb(void){}
static void spi_session_stop(uint32_t id){assert(id==99);session_stops++;}
static esp_err_t spi_session_set_ack_interval(uint32_t id,uint32_t interval){
 assert(id==99&&interval==100);ack_settings++;return ack_fails?ESP_FAIL:ESP_OK;
}
static uint32_t spi_session_start(int id,const uint8_t *payload,size_t n,void(*cb)(void),void(*lost)(void)){
 assert(id==SPI_ID_WIFI_APP_SNIFFER&&n==(expect_preserve?5:4)&&cb&&lost);
 assert(payload[0]==WIFI_SNIFFER_TYPE_RAW&&payload[1]==(expect_preserve?0:6)&&payload[2]==0);
 if(expect_preserve)assert(payload[3]==0&&payload[4]==1);
 session_starts++;return fail_session?SPI_SESSION_INVALID_ID:99;
}
static uint32_t spi_session_start_ap_monitor(const uint8_t *payload,size_t n,res_handle_t lease,void(*cb)(void),void(*lost)(void)){
 assert(lease==7);borrowed_starts++;return spi_session_start(SPI_ID_WIFI_APP_SNIFFER,payload,n,cb,lost);
}
static void wifi_sniffer_set_snaplen(int len){assert(len==2048);}
static void auto_capture_path(int type,bool monitor,char *out,size_t n){(void)type;(void)monitor;snprintf(out,n,"auto.pcap");}
static int wifi_ap_capture_start(void){return 0;}
static void write_ap_frame(void){}
static int wifi_capture_queue_start(void(*cb)(void)){assert(cb);return 0;}
static void led_signal_error(void){}
static void led_signal_info(void){}
static void observe_cb(const uint8_t*d,uint16_t n,int8_t rssi,uint8_t ch){(void)d;(void)n;(void)rssi;(void)ch;}
static void *xSemaphoreCreateMutexStatic(void *p) { return p; }
static void xSemaphoreTake(void *p,int t) {(void)t;assert(p);}
static void xSemaphoreGive(void *p) {assert(p);}
static void ensure_parent_dir(const char *p) {(void)p;}
static uint16_t channel_to_freq(uint8_t ch) {return 2407+ch*5;}
static storage_stream_t storage_stream_open(const char *p,const char *mode) {
 (void)p;(void)mode; opens++;stream.bytes=0;return fail_open?NULL:&stream;
}
static int storage_stream_write(storage_stream_t p,const void *data,size_t len) {
 assert(p);assert(data);writes++; if(writes==fail_write)return ESP_FAIL;p->bytes+=len;return ESP_OK;
}
static int storage_stream_flush(storage_stream_t p) {assert(p);return flush_error;}
static int storage_stream_close(storage_stream_t p) {assert(p);closes++;return close_error;}
static size_t storage_stream_bytes_written(storage_stream_t p) {return p?p->bytes:0;}
typedef struct {uint32_t magic_number;uint16_t version_major,version_minor;uint32_t thiszone,sigfigs,snaplen,network;} pcap_global_header_t;
typedef struct {uint32_t ts_sec,ts_usec,incl_len,orig_len;} pcap_packet_header_t;
"""
a=s.index("typedef struct {");b=s.index("radiotap_header_t;",a)+len("radiotap_header_t;")
tests=r"""
int main(void) {
 fail_open=true;assert(!wifi_sniffer_start_capture("test.pcap"));assert(!s_capture_stream);
 fail_open=false;fail_write=1;assert(!wifi_sniffer_start_capture("test.pcap"));assert(!s_capture_stream && closes==1);
 fail_write=0;flush_error=ESP_FAIL;assert(!wifi_sniffer_start_capture("test.pcap"));assert(!s_capture_stream);
 flush_error=0;assert(wifi_sniffer_start_capture("test.pcap"));assert(wifi_sniffer_get_capture_size()==24);
 assert(!wifi_sniffer_start_capture("other.pcap"));
 uint8_t frame[24]={0};emit_frame(frame,sizeof(frame),-50,1);assert(wifi_sniffer_flush_capture()==0);
 s_session_id=2;int old_writes=writes;emit_frame(frame,sizeof(frame),-50,1);assert(writes==old_writes);s_session_id=1;
 fail_write=writes+2;emit_frame(frame,sizeof(frame),-50,1);
 assert(wifi_sniffer_flush_capture()==ESP_FAIL);int count=writes;
 emit_frame(frame,sizeof(frame),-50,1);assert(writes==count);
 assert(!wifi_sniffer_stop_capture());assert(!s_capture_stream);
 assert(wifi_sniffer_start_capture("test.pcap"));close_error=ESP_FAIL;
 assert(!wifi_sniffer_stop_capture());assert(!s_capture_stream);
 // Observer needs no capture file and rejects conflict before touching callback state.
 s_session_id=SPI_SESSION_INVALID_ID;close_error=flush_error=0;s_capture_error=0;
 int old_opens=opens;
 assert(!wifi_sniffer_start_observer(0,observe_cb));assert(!wifi_sniffer_start_observer(6,NULL));
 assert(wifi_sniffer_start_capture("existing.pcap"));s_stream_cb=NULL;
 assert(!wifi_sniffer_start_observer(6,observe_cb));assert(s_stream_cb==NULL&&s_capture_stream);assert(wifi_sniffer_stop_capture());
 old_opens=opens;assert(wifi_sniffer_start_observer(6,observe_cb));assert(opens==old_opens&&s_stream_cb==observe_cb&&s_capture_mutex&&session_starts==1);
 assert(ack_settings==1);
 assert(!wifi_sniffer_start_observer(6,observe_cb));wifi_sniffer_stop();assert(s_stream_cb==NULL&&s_session_id==SPI_SESSION_INVALID_ID);
 ack_fails=true;int old_stops=session_stops;
 assert(!wifi_sniffer_start_observer(6,observe_cb));assert(session_stops==old_stops+1&&ack_settings==2);
 assert(s_session_id==SPI_SESSION_INVALID_ID&&s_stream_cb==NULL&&s_capture_stream==NULL);
 ack_fails=false;
 assert(start_internal(&(wifi_sniffer_start_config_t){.type=WIFI_SNIFFER_TYPE_RAW,.channel=6}));
 assert(ack_settings==2&&s_capture_stream);
 wifi_sniffer_capture_status_t snapshot;assert(wifi_sniffer_capture_status(NULL)==ESP_ERR_INVALID_ARG);
 assert(wifi_sniffer_capture_status(&snapshot)==ESP_OK&&snapshot.running&&snapshot.bytes>0);
 size_t captured_bytes=snapshot.bytes;wifi_sniffer_stop();
 assert(wifi_sniffer_capture_status(&snapshot)==ESP_OK&&!snapshot.running&&snapshot.bytes==captured_bytes&&snapshot.error==ESP_OK);

 expect_preserve=true;int before=session_starts;old_opens=opens;
 assert(!wifi_sniffer_start_current_channel((wifi_sniffer_type_t)-1));assert(session_starts==before&&opens==old_opens);
 assert(!start_internal(&(wifi_sniffer_start_config_t){.type=WIFI_SNIFFER_TYPE_RAW,.channel=6,.preserve_channel=true}));
 assert(wifi_sniffer_start_current_channel(WIFI_SNIFFER_TYPE_RAW));assert(s_capture_stream&&opens==old_opens+1);wifi_sniffer_stop();
 fail_session=true;assert(!wifi_sniffer_start_current_channel(WIFI_SNIFFER_TYPE_RAW));assert(!s_capture_stream&&s_stream_cb==NULL&&s_session_id==SPI_SESSION_INVALID_ID);
 fail_session=false;before=session_starts;
 assert(!wifi_sniffer_start_current_channel_with_lease(WIFI_SNIFFER_TYPE_RAW,0));
 assert(!wifi_sniffer_start_current_channel_with_lease(WIFI_SNIFFER_TYPE_RAW,6));assert(session_starts==before);
 assert(wifi_sniffer_start_current_channel_with_lease(WIFI_SNIFFER_TYPE_RAW,7));assert(borrowed_starts==1);wifi_sniffer_stop();
 fail_session=true;assert(!wifi_sniffer_start_current_channel_with_lease(WIFI_SNIFFER_TYPE_RAW,7));assert(!s_capture_stream&&s_session_id==SPI_SESSION_INVALID_ID);
 fail_session=false;fail_open=true;before=session_starts;assert(!wifi_sniffer_start_current_channel(WIFI_SNIFFER_TYPE_RAW));assert(session_starts==before&&!s_capture_stream);
 s_is_ap_capture=true;s_capture_error=ESP_OK;ap_bytes=4567;queue_error=ESP_FAIL;
 assert(!wifi_sniffer_stop_capture());assert(!s_is_ap_capture);
 assert(wifi_sniffer_capture_status(&snapshot)==ESP_OK&&snapshot.bytes==4567&&snapshot.error==ESP_FAIL);
 puts("PASS: current-channel SD capture wire payload and open/session failure cleanup; PCAP failures, observer without storage, ACK opt-in and failure cleanup, capture isolation, session conflict and callback preservation");
}
"""
with tempfile.TemporaryDirectory(prefix="sniffer-pcap-") as tmp:
    path=Path(tmp);c=path/"test.c"
    config=s[s.index("typedef struct {\n  wifi_sniffer_type_t type;"):s.index("} wifi_sniffer_start_config_t;")+len("} wifi_sniffer_start_config_t;")]
    c.write_text(fakes+s[a:b]+"\n"+config+"\n"+"\n".join(function(n) for n in ["emit_frame","wifi_sniffer_capture_status","wifi_sniffer_start_capture","wifi_sniffer_flush_capture","wifi_sniffer_stop_capture","wifi_sniffer_get_capture_size","start_internal","wifi_sniffer_start_current_channel","wifi_sniffer_start_current_channel_with_lease","wifi_sniffer_start_observer","wifi_sniffer_stop"])+tests)
    binary=path/"test"
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize="+os.environ.get("HIGHBOY_SANITIZERS", "address,undefined"),"-fno-sanitize-recover=all",str(c),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
