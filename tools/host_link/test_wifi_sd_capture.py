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


"""Exercise the native Companion SD capture worker and ticket lifecycle."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/"firmware_p4/components/Service/host_link/host_link_wifi_capture.c").read_text()
production=source[source.index('#define CAPTURE_STACK_BYTES'):]
fixture=r"""
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)p)
#define portEXIT_CRITICAL(p) ((void)p)
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 259
#define ESP_ERR_NO_MEM 257
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGE(...) ((void)TAG)
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_INVALID_ARG 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_HOST_WIFI_CAPTURE_START 0x1b0
#define SPI_ID_HOST_WIFI_CAPTURE_STATUS 0x1b1
#define SPI_ID_HOST_WIFI_CAPTURE_STOP 0x1b2
#define SPI_ID_HOST_WIFI_CAPTURE_DETAILS 0x1b3
#define EXT_RAM_BSS_ATTR
#define WIFI_AP_CAPTURE_RECENT_COUNT 8
#define WIFI_AP_CAPTURE_MAC_SIZE 6
#define WIFI_AP_CAPTURE_FILENAME_SIZE 64
typedef struct {uint8_t bssid[6];char filename[64];uint32_t frames;bool has_ssid;} wifi_ap_capture_saved_t;
typedef struct {wifi_ap_capture_saved_t recent[8];size_t count,bytes;uint32_t frames,pending,queue_peak,dropped,discarded;} wifi_ap_capture_snapshot_t;
static int wifi_sniffer_capture_snapshot(wifi_ap_capture_snapshot_t*out){memset(out,0,sizeof(*out));out->count=1;out->frames=7;out->dropped=2;out->recent[0].bssid[0]=0xaa;out->recent[0].frames=7;out->recent[0].has_ssid=true;strcpy(out->recent[0].filename,"test.pcap");return 0;}
#define SYS_PRIO_SERVICE_LO 1
#define SYS_CORE_RADIO 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define WIFI_SNIFFER_TYPE_RAW 4
#define WIFI_SNIFFER_TYPE_BEACON 0
#define WIFI_SNIFFER_TYPE_PROBE 1
#define WIFI_SNIFFER_TYPE_EAPOL 2
#define WIFI_SNIFFER_TYPE_PMKID 3
typedef int wifi_sniffer_type_t;
static int expected_filter=4;
typedef struct {bool running;int error;size_t bytes;char path[256];} wifi_sniffer_capture_status_t;
static bool stream_active,fail_task,fail_start;
static int mode,starts,stops,deletes,reads;
static void (*task)(void*);
void host_wifi_capture_stop(void);
static void led_signal_info(void){}
static void led_signal_error(void){}
static bool host_stream_is_active(void){return stream_active;}
static int xTaskCreatePinnedToCoreWithCaps(void(*fn)(void*),const char*n,unsigned stack,void*arg,int prio,void*out,int core,int caps){
 (void)n;(void)arg;(void)prio;(void)out;assert(stack==6144&&core==0&&caps==3);if(fail_task)return 0;task=fn;return 1;
}
typedef unsigned res_handle_t;
#define RES_HANDLE_NONE 0
static res_handle_t web_lease;
static unsigned borrowed_starts;
static res_handle_t host_link_web_get_wifi_lease(void){return web_lease;}
static bool wifi_sniffer_start_current_channel(int type){assert(type==expected_filter);starts++;return !fail_start;}
static bool wifi_sniffer_start_current_channel_with_lease(int type,res_handle_t lease){assert(lease==7);borrowed_starts++;return wifi_sniffer_start_current_channel(type);}

static void wifi_sniffer_stop(void){stops++;}
static int wifi_sniffer_capture_status(wifi_sniffer_capture_status_t*out){
 reads++;out->running=stops==0&&mode!=1;out->bytes=1234;strcpy(out->path,"/sdcard/wifi/pcap/test.pcap");out->error=mode==2|| (mode==3&&stops)?ESP_FAIL:0;return 0;
}
static void vTaskDelay(int ticks){assert(ticks==250);host_wifi_capture_stop();}
static void vTaskDeleteWithCaps(void*p){assert(!p);deletes++;}
/* PRODUCTION */
int main(void){
 uint8_t out[625],ticket[4]={0};uint16_t length;
 stream_active=true;assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==SPI_STATUS_BUSY);stream_active=false;
 fail_task=true;assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==SPI_STATUS_ERROR);assert(!host_wifi_capture_is_active());fail_task=false;
 for(mode=0;mode<4;mode++){
  stops=0;assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==0);assert(length==4);memcpy(ticket,out,4);assert(host_wifi_capture_is_active());
  assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==SPI_STATUS_BUSY);
  uint8_t stale[4]={0};assert(host_wifi_capture_handle(0x1b2,stale,4,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
  task(NULL);assert(!host_wifi_capture_is_active()&&stops==1);
  assert(host_wifi_capture_handle(0x1b1,ticket,4,out,sizeof(out),&length)==0);assert(length==273&&out[4]==(mode?CAPTURE_ERROR:CAPTURE_DONE));
  uint64_t bytes=0;memcpy(&bytes,out+9,8);assert(bytes==1234);assert(strcmp((char*)out+17,"/sdcard/wifi/pcap/test.pcap")==0);
 }
 fail_start=true;stops=0;assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==0);task(NULL);assert(!stops&&!host_wifi_capture_is_active());fail_start=false;
 assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==0);int before=starts;
 assert(host_wifi_capture_handle(0x1b2,NULL,0,out,sizeof(out),&length)==0);task(NULL);assert(starts==before&&!host_wifi_capture_is_active());
 assert(deletes==6);
 for(uint8_t filter=0;filter<5;filter++){
  mode=0;stops=0;expected_filter=filter==0?4:filter-1;
  assert(host_wifi_capture_handle(0x1b0,&filter,1,out,sizeof(out),&length)==0);memcpy(ticket,out,4);task(NULL);
  int result=host_wifi_capture_handle(0x1b3,ticket,4,out,sizeof(out),&length);
  if(filter<3){assert(result==SPI_STATUS_UNSUPPORTED);}else{assert(result==0&&length==100&&out[4]==1&&out[25]==0xaa&&out[31]==1);assert(strcmp((char*)out+36,"test.pcap")==0);uint32_t lost;memcpy(&lost,out+17,4);assert(lost==2);}

 }
 uint8_t invalid=5;assert(host_wifi_capture_handle(0x1b0,&invalid,1,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(deletes==11);
 web_lease=7;mode=0;expected_filter=4;
 assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==0);task(NULL);assert(borrowed_starts==1&&!host_wifi_capture_is_active());
 web_lease=0;assert(host_wifi_capture_handle(0x1b0,NULL,0,out,sizeof(out),&length)==0);task(NULL);assert(borrowed_starts==1);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='wifi-sd-capture-') as temp:
 path=Path(temp);(path/'test.c').write_text(fixture.replace('/* PRODUCTION */',production))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True,timeout=10)
print('Native SD capture admission, cancellation, lost session, write and close failures passed')
