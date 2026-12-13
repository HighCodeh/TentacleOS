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

"""Run the production session worker with a simulated clock and C5 ACK window."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/spi_bridge"
NOTICE = (SERVICE / "spi_session.c").read_text().split('#include', 1)[0]
FAKES = r'''
#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
typedef int esp_err_t;
typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
typedef uint16_t spi_id_t;
typedef int res_id_t;
typedef int res_handle_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define SPI_SESSION_INVALID_ID 0
#define SPI_PROTOCOL_H
#define SPI_SESSION_WINDOW 64u
#define SPI_CAT_BT 4
#define SPI_CMD_CAT(id) ((id) >> 8)
#define SPI_WIFI_BAND_DUAL 0
#define SPI_ID_WIFI_APP_SNIFFER 0x325
#define SPI_ID_SESSION_HEARTBEAT 0x110
#define SPI_ID_SESSION_STOP 0x111
#define SPI_ID_SESSION_LOST 0x112
#define SPI_SYNC_BYTE 0xAA
#define SPI_TYPE_RESP 2
#define RES_BLE 2
#define RES_WIFI 1
#define RES_LANE_MAIN 0
#define RES_OWNER_UI 1
#define RES_HANDLE_NONE 0
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
typedef struct { uint8_t sync,type; } spi_header_t;
typedef struct { uint32_t session_id; } spi_session_resp_t;
typedef struct { uint32_t session_id,last_acked_seq; } spi_heartbeat_req_t;
typedef struct { uint8_t alive; } spi_heartbeat_resp_t;
typedef struct { uint32_t session_id; } spi_session_stop_req_t;
typedef struct { uint32_t session_id,seq; } spi_stream_meta_t;
typedef struct { uint32_t session_id; uint16_t cmd; } spi_session_lost_t;
typedef struct { res_id_t id; int lane,owner_kind; void *owner_task; bool allow_preempt;
                 void (*on_revoke)(void*); void *user; } res_request_t;
static TickType_t ticks;
static uint64_t elapsed_ms,stop_at;
static unsigned notifications,wait_calls,heartbeat_calls,stop_calls,delivered,lost_calls;
static unsigned warning_led,info_led,error_led,releases;
static uint32_t peer_id,peer_sent,peer_acked,heartbeats[64];
static uint64_t heartbeat_times[64];
static bool refill_window,fail_heartbeat,stop_in_heartbeat,disable_at_1900,repeat_stop;
static int mutex_depth;
static void (*created_task)(void*);
static void *created_arg;
static jmp_buf task_exit;
static void wait_event(void);
static void heartbeat_event(void);
static void stop_event(void);
static SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void*)1;}
static int xSemaphoreTake(SemaphoreHandle_t m,TickType_t wait){(void)wait;assert(m&&mutex_depth==0);mutex_depth++;return pdTRUE;}
static void xSemaphoreGive(SemaphoreHandle_t m){assert(m&&mutex_depth==1);mutex_depth--;}
static TickType_t xTaskGetTickCount(void){return ticks;}
static void xTaskNotifyGive(TaskHandle_t task){assert(task==(void*)2);notifications++;}
static unsigned ulTaskNotifyTake(int clear,TickType_t wait){
 assert(clear==pdTRUE&&wait>0&&mutex_depth==0);wait_calls++;
 if(notifications){unsigned result=notifications;notifications=0;return result;}
 ticks+=wait;elapsed_ms+=wait;wait_event();return 0;
}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,int stack,void *arg,
                                 int priority,TaskHandle_t *out,int core){
 (void)name;assert(stack==3072&&priority==SYS_PRIO_SERVICE_HI&&core==SYS_CORE_RADIO);
 created_task=fn;created_arg=arg;*out=(void*)2;return pdPASS;
}
static void vTaskDelete(void *task){assert(task==NULL&&mutex_depth==0);longjmp(task_exit,1);}
static void led_signal_warning(void){warning_led++;}
static void led_signal_info(void){info_led++;}
static void led_signal_error(void){error_led++;}
static void resource_mgr_init(void){}
static bool deny_acquire,invalidate_start,fail_start,lease_valid=true;
static unsigned acquisitions,start_calls;
static int resource_acquire(const res_request_t *req,res_handle_t *out){assert(req);acquisitions++;if(deny_acquire)return ESP_FAIL;*out=3;return ESP_OK;}
static void resource_release(res_handle_t h){if(h)releases++;}
static bool resource_handle_valid(res_handle_t h){return h==3&&lease_valid;}
static void spi_bridge_register_stream_cb(spi_id_t id,void(*cb)(spi_id_t,const uint8_t*,uint8_t)){assert(id&&cb);}
static void spi_bridge_unregister_stream_cb(spi_id_t id){assert(id);}
static uint32_t spi_bridge_link_generation(void){return 1;}
static bool spi_bridge_is_alive(void){return true;}
static int spi_bridge_get_timeout(spi_id_t id){assert(id);return 1000;}
static const char *esp_err_to_name(int error){(void)error;return "error";}
static int stop_result;
static esp_err_t spi_bridge_send_command(spi_id_t id,const uint8_t *data,uint8_t length,
                                        spi_header_t *header,uint8_t *out,size_t capacity,int timeout){
 assert(mutex_depth==0&&timeout==1000);
 if(id==SPI_ID_SESSION_HEARTBEAT){
  assert(length==sizeof(spi_heartbeat_req_t)&&capacity==sizeof(spi_heartbeat_resp_t));
  spi_heartbeat_req_t req;memcpy(&req,data,sizeof(req));assert(req.session_id==peer_id);
  assert(heartbeat_calls<64);heartbeats[heartbeat_calls]=req.last_acked_seq;
  heartbeat_times[heartbeat_calls++]=elapsed_ms;
  ((spi_heartbeat_resp_t*)out)->alive=!fail_heartbeat;
  if(!fail_heartbeat&&req.last_acked_seq>peer_acked)peer_acked=req.last_acked_seq;
  heartbeat_event();return fail_heartbeat?ESP_FAIL:ESP_OK;
 }
 if(id==SPI_ID_SESSION_STOP){assert(length==sizeof(spi_session_stop_req_t));stop_calls++;stop_event();return stop_result;}
 start_calls++;if(fail_start)return ESP_FAIL;if(invalidate_start)lease_valid=false;
 assert(header&&out&&capacity==sizeof(spi_session_resp_t));
 header->sync=SPI_SYNC_BYTE;header->type=SPI_TYPE_RESP;
 ((spi_session_resp_t*)out)->session_id=++peer_id;return ESP_OK;
}
'''
TEST = r'''
#include "spi_session.c"
static void receive_stream(const uint8_t *data,uint8_t length){
 assert(data&&length==1&&spi_session_callback_id()==peer_id);delivered++;
}
static void lost(uint32_t id,spi_id_t op){assert(id==peer_id&&op);lost_calls++;}
static void feed(uint32_t session,uint32_t sequence){
 struct {spi_stream_meta_t meta;uint8_t byte;} packet={.meta={session,sequence},.byte=42};
 unsigned calls=heartbeat_calls;
 on_session_stream(SPI_ID_WIFI_APP_SNIFFER,(const uint8_t*)&packet,sizeof(packet.meta)+1);
 assert(heartbeat_calls==calls); // RX callback never performs SPI.
}
static void fill_window(void){
 while((uint32_t)(peer_sent-peer_acked)<SPI_SESSION_WINDOW)feed(peer_id,++peer_sent);
}
static void wait_event(void){
 if(disable_at_1900&&elapsed_ms==1900){
  disable_at_1900=false;assert(spi_session_set_ack_interval(peer_id,0)==ESP_OK);
 }
 if(stop_at&&elapsed_ms>=stop_at&&s_state.session_id!=0)assert(spi_session_stop(peer_id)==ESP_OK);
}
static void heartbeat_event(void){
 if(stop_in_heartbeat){assert(spi_session_stop(peer_id)==ESP_OK);return;}
 if(refill_window&&!fail_heartbeat)fill_window();
}
static void stop_event(void){
 if(!repeat_stop)return;
 repeat_stop=false;unsigned old_notifications=notifications,old_delivered=delivered;
 assert(spi_session_stop(peer_id)==ESP_ERR_INVALID_STATE);
 assert(notifications==old_notifications);
 feed(peer_id,++peer_sent);assert(delivered==old_delivered);
 assert(spi_session_set_ack_interval(peer_id,100)==ESP_ERR_NOT_FOUND);
}
static void reset(void){
 deny_acquire=invalidate_start=fail_start=false;lease_valid=true;acquisitions=start_calls=0;
 s_state=(session_state_t){0};s_mutex=NULL;s_initialized=false;s_res_handle=RES_HANDLE_NONE;
 ticks=elapsed_ms=stop_at=notifications=wait_calls=heartbeat_calls=stop_calls=delivered=lost_calls=0;
 warning_led=info_led=error_led=releases=0;peer_id=10;peer_sent=peer_acked=0;
 refill_window=fail_heartbeat=stop_in_heartbeat=disable_at_1900=repeat_stop=false;mutex_depth=0;
 memset(heartbeats,0,sizeof(heartbeats));memset(heartbeat_times,0,sizeof(heartbeat_times));
}
static void start(spi_id_t op){
 uint32_t id=spi_session_start(op,NULL,0,receive_stream,lost);assert(id==peer_id);
 assert(created_task==heartbeat_task&&s_state.ack_interval_ms==0);
}
static void run(uint64_t duration){
 stop_at=elapsed_ms+duration;
 if(setjmp(task_exit)==0){created_task(created_arg);assert(false);}
 assert(mutex_depth==0);
}
int main(void){
 reset();assert(spi_session_set_ack_interval(11,100)==ESP_ERR_INVALID_STATE);
 start(SPI_ID_WIFI_APP_SNIFFER);
 assert(spi_session_set_ack_interval(peer_id,49)==ESP_ERR_INVALID_ARG);
 assert(spi_session_set_ack_interval(peer_id,2001)==ESP_ERR_INVALID_ARG);
 assert(spi_session_set_ack_interval(peer_id+1,100)==ESP_ERR_NOT_FOUND);
 assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 refill_window=true;fill_window();assert(delivered==64&&heartbeat_calls==0);
 run(450);
 assert(heartbeat_calls==4&&delivered==320&&stop_calls==1);
 for(unsigned i=0;i<4;i++){assert(heartbeat_times[i]==(i+1)*100);assert(heartbeats[i]==(i+1)*64);}

 // No progress means keepalive only, even when fast ACK is enabled.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 run(4500);assert(heartbeat_calls==2&&heartbeat_times[0]==2000&&heartbeat_times[1]==4000);
 assert(heartbeats[0]==0&&heartbeats[1]==0);
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 disable_at_1900=true;run(4500);
 assert(heartbeat_calls==2&&heartbeat_times[0]==2000&&heartbeat_times[1]==4000);

 // Sniffers remain opt-in; BLE/other operations retain their original heartbeat cadence.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);fill_window();run(4500);
 assert(heartbeat_calls==2&&heartbeat_times[0]==2000&&heartbeats[0]==64);
 reset();start(0x461);assert(spi_session_set_ack_interval(peer_id,100)==ESP_ERR_NOT_SUPPORTED);
 fill_window();run(4500);assert(heartbeat_calls==2&&heartbeat_times[0]==2000);
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,50)==ESP_OK);
 assert(spi_session_set_ack_interval(peer_id,0)==ESP_OK);fill_window();run(4500);
 assert(heartbeat_calls==2&&heartbeat_times[0]==2000);
 reset();uint32_t no_stream=spi_session_start(SPI_ID_WIFI_APP_SNIFFER,NULL,0,NULL,lost);
 assert(spi_session_set_ack_interval(no_stream,100)==ESP_ERR_NOT_SUPPORTED);run(100);

 // Gaps advance the ACK; duplicates, old and foreign records cannot refresh observations.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 feed(peer_id,1);feed(peer_id,7);feed(peer_id,7);feed(peer_id,3);feed(peer_id+1,9);
 assert(delivered==2&&s_state.last_received_seq==7);run(2300);
 assert(heartbeat_calls==2&&heartbeats[0]==7&&heartbeat_times[0]==100&&heartbeat_times[1]==2100);

 // Tick deadlines use modular arithmetic; true stream-sequence wrap is explicit loss.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);ticks=UINT32_MAX-49;
 assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);refill_window=true;fill_window();run(250);
 assert(heartbeat_calls==2&&heartbeat_times[0]==100&&heartbeat_times[1]==200);
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 feed(peer_id,UINT32_MAX);feed(peer_id,0);
 assert(delivered==1&&lost_calls==1&&!spi_session_is_active(peer_id));
 run(100);assert(heartbeat_calls==0);

 // Faster ACKs must not shorten the original two-second failure retry budget.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 fill_window();fail_heartbeat=true;run(10000);
 assert(heartbeat_calls==3&&heartbeat_times[0]==100&&heartbeat_times[1]==2100&&heartbeat_times[2]==4100);
 assert(lost_calls==1&&!spi_session_is_active(peer_id));

 // A rejected cleanup must retain ownership and allow a checked retry.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);stop_result=ESP_FAIL;
 assert(spi_session_stop(peer_id)==ESP_FAIL&&spi_session_is_active(peer_id));
 assert(s_state.stop_requested&&!s_state.stop_in_flight);
 assert(spi_session_start(SPI_ID_WIFI_APP_SNIFFER,NULL,0,receive_stream,lost)==SPI_SESSION_INVALID_ID);
 stop_result=ESP_OK;assert(spi_session_stop(peer_id)==ESP_OK&&!spi_session_is_active(peer_id));
 // Stop before and during RPC, plus replacement, cannot ACK or invalidate a new owner.
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 fill_window();repeat_stop=true;assert(spi_session_stop(peer_id)==ESP_OK);assert(stop_calls==1);
 assert(spi_session_set_ack_interval(peer_id,100)==ESP_ERR_NOT_FOUND);run(100);
 assert(heartbeat_calls==0&&lost_calls==0);
 reset();start(SPI_ID_WIFI_APP_SNIFFER);assert(spi_session_set_ack_interval(peer_id,100)==ESP_OK);
 fill_window();stop_in_heartbeat=true;fail_heartbeat=true;run(1000);
 assert(heartbeat_calls==1&&lost_calls==0&&warning_led==0);
 reset();start(SPI_ID_WIFI_APP_SNIFFER);uint32_t old_id=peer_id;
 start(0x461);assert(s_state.ack_interval_ms==0);created_arg=(void*)(uintptr_t)old_id;run(100);
 assert(heartbeat_calls==0&&spi_session_is_active(peer_id));
 const uint8_t monitor[5]={0,0,1,0,1};
 reset();deny_acquire=true;
 assert(spi_session_start_ap_monitor(monitor,5,3,receive_stream,lost)==peer_id);
 assert(acquisitions==0&&start_calls==1&&s_res_handle==RES_HANDLE_NONE);
 assert(spi_session_stop(peer_id)==ESP_OK&&releases==0&&lease_valid);
 reset();deny_acquire=true;assert(spi_session_start(0x326,NULL,0,receive_stream,lost)==0);assert(start_calls==0);
 for(unsigned bad=0;bad<4;bad++){
  reset();uint8_t params[5];memcpy(params,monitor,5);params[(unsigned[]){1,2,3,4}[bad]]=bad==3?0:2;
  assert(spi_session_start_ap_monitor(params,5,3,receive_stream,lost)==0);assert(start_calls==0&&acquisitions==0&&releases==0);
 }
 reset();lease_valid=false;assert(spi_session_start_ap_monitor(monitor,5,3,receive_stream,lost)==0);assert(start_calls==0);
 reset();fail_start=true;assert(spi_session_start_ap_monitor(monitor,5,3,receive_stream,lost)==0);assert(releases==0&&s_state.session_id==0);
 reset();invalidate_start=true;assert(spi_session_start_ap_monitor(monitor,5,3,receive_stream,lost)==0);assert(stop_calls==1&&releases==0&&s_state.session_id==0);
 reset();assert(spi_session_start_ap_monitor(monitor,5,2,receive_stream,lost)==0);assert(start_calls==0);
 puts("PASS: production worker ACK window, progress/idle cadence, opt-in isolation, sequence gaps/duplicates, clock wrap, explicit sequence-wrap loss, retries and stop/replacement races");
}
'''
with tempfile.TemporaryDirectory(prefix="session-ack-") as directory:
    work = Path(directory)
    (work / "fakes.h").write_text(NOTICE + FAKES)
    for name in ("esp_err.h", "esp_log.h", "led_control.h", "freertos/FreeRTOS.h",
                 "freertos/semphr.h", "freertos/task.h", "sys_prio.h", "resource_mgr.h",
                 "spi_bridge.h", "spi_timeouts.h", "spi_protocol.h"):
        target = work / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(NOTICE + '#include "fakes.h"\n')
    source = work / "test.c"
    source.write_text(NOTICE + '#include "fakes.h"\n' + TEST)
    binary = work / "test"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-Wno-unused-parameter", "-fsanitize=undefined,bounds", "-fno-sanitize-recover=all",
                    "-I" + str(work), "-I" + str(SERVICE), "-I" + str(SERVICE / "include"),
                    str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=15)
