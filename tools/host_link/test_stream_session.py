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


"""Exercise the real Host Link stream admission and session controls."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/"firmware_p4/components/Service/host_link/host_link_stream.c").read_text()
production=source[source.index('static const char *TAG'):source.index('// spi_session callback:')]
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
typedef int esp_err_t;
typedef unsigned res_handle_t;
#define RES_HANDLE_NONE 0
#define SPI_ID_WIFI_APP_SNIFFER 0x125
static res_handle_t web_lease;
static unsigned borrowed_starts;
static res_handle_t host_link_web_get_wifi_lease(void){return web_lease;}
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef uint16_t spi_id_t;
#define ESP_OK 0
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NO_MEM 3
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_UNSUPPORTED 3
#define SPI_STATUS_BUSY 4
static bool host_wifi_capture_is_active(void){return false;}
#define SPI_MAX_PAYLOAD 255
#define SPI_SESSION_INVALID_ID 0
#define SPI_ID_SESSION_HEARTBEAT 0xfff0
#define SPI_ID_SESSION_STOP 0xfff2
#define portMAX_DELAY 0
#define pdPASS 1
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define ESP_LOGE(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
static bool fail_task,fail_session,held;
static unsigned creates,starts,stops;
static int64_t now;
static void led_signal_error(void){}
static void *xSemaphoreCreateMutex(void){return (void *)1;}
static void xSemaphoreTake(void *mutex,int ticks){(void)ticks;assert(mutex&&!held);held=true;}
static void xSemaphoreGive(void *mutex){assert(mutex&&held);held=false;}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int stack,void *arg,int priority,void **out,int core){(void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)core;creates++;if(fail_task)return 0;*out=(void *)1;return 1;}
static uint32_t spi_session_start(uint16_t cmd,const uint8_t *payload,uint8_t len,void (*stream)(const uint8_t*,uint8_t),void (*lost)(uint32_t,spi_id_t)){(void)cmd;(void)payload;(void)len;(void)stream;(void)lost;starts++;return fail_session?0:9;}
static uint32_t spi_session_start_ap_monitor(const uint8_t *payload,uint8_t len,res_handle_t lease,void (*stream)(const uint8_t*,uint8_t),void (*lost)(uint32_t,spi_id_t)){assert(lease==7);borrowed_starts++;return spi_session_start(SPI_ID_WIFI_APP_SNIFFER,payload,len,stream,lost);}
bool host_stream_is_active(void);
static int stop_error;
static int spi_session_stop(uint32_t id){assert(!held&&id==9);assert(host_stream_is_active());stops++;return stop_error;}
static uint32_t host_link_output_generation(void){return 42;}
static int64_t esp_timer_get_time(void){return now;}
/* PRODUCTION */
static void on_stream(const uint8_t *data,uint8_t len){(void)data;(void)len;}
static void on_lost(uint32_t id,spi_id_t op){(void)id;(void)op;}
static void watchdog_task(void *arg){(void)arg;}
int main(void){
assert(!host_stream_is_active());
 uint8_t out[8],payload[8]={9};uint16_t length=99;
 assert(host_stream_start(0x125,NULL,1,out,8,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_stream_start(0x125,payload,1,NULL,8,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_stream_start(0x125,payload,1,out,8,NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_stream_start(0x125,payload,1,out,8,&length)==SPI_STATUS_ERROR);
 assert(!starts);assert(host_link_stream_init()==0);
 fail_task=true;assert(host_stream_start(0x125,payload,1,out,8,&length)==SPI_STATUS_ERROR);assert(!starts&&!s_watchdog);
 fail_task=false;fail_session=true;assert(host_stream_start(0x125,payload,1,out,8,&length)==SPI_STATUS_ERROR);assert(!s_session_id);
 fail_session=false;assert(host_stream_start(0x125,payload,1,out,8,&length)==0);assert(length==4&&out[0]==9&&s_generation==42);assert(host_stream_is_active());
 unsigned count=creates;now=100;
 payload[0]=8;assert(host_stream_session_ctrl(SPI_ID_SESSION_HEARTBEAT,payload,8,out,8,&length)==SPI_STATUS_INVALID_ARG);assert(s_last_app_hb_us==0);
 assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==SPI_STATUS_INVALID_ARG);assert(!stops&&s_session_id==9);
 payload[0]=9;assert(host_stream_session_ctrl(SPI_ID_SESSION_HEARTBEAT,payload,4,out,8,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_stream_session_ctrl(SPI_ID_SESSION_HEARTBEAT,payload,8,out,8,&length)==0);assert(out[0]==1&&length==1&&s_last_app_hb_us==100);
 assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==0);assert(stops==1&&!s_session_id&&!s_generation);assert(!host_stream_is_active());
 payload[0]=0;assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==0);assert(stops==1);
 assert(host_stream_start(0x125,payload,1,out,8,&length)==0);assert(creates==count);
 assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==0);assert(stops==2);
 assert(host_stream_start(0x261,NULL,0,out,8,&length)==0);
 assert(length==4&&s_session_op==0x261&&s_session_id==9);
 assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==0);assert(stops==3);

 assert(host_stream_start(0x261,NULL,0,out,8,&length)==0);
 stop_error=1;assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==SPI_STATUS_BUSY);
 assert(host_stream_is_active()&&s_session_id==9&&s_cleanup_pending);
 assert(host_stream_start(0x261,NULL,0,out,8,&length)==SPI_STATUS_BUSY);
 stop_error=0;assert(host_stream_session_ctrl(SPI_ID_SESSION_STOP,payload,4,out,8,&length)==SPI_STATUS_OK);
 assert(!host_stream_is_active()&&!s_cleanup_pending);
 web_lease=7;assert(host_stream_start(SPI_ID_WIFI_APP_SNIFFER,NULL,0,out,8,&length)==SPI_STATUS_OK);
 assert(borrowed_starts==1);host_stream_teardown();assert(!host_stream_is_active());
 assert(host_stream_start(0x261,NULL,0,out,8,&length)==SPI_STATUS_OK);assert(borrowed_starts==1);host_stream_teardown();
 web_lease=0;assert(host_stream_start(SPI_ID_WIFI_APP_SNIFFER,NULL,0,out,8,&length)==SPI_STATUS_OK);assert(borrowed_starts==1);host_stream_teardown();

 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="host-stream-") as temp:
 path=Path(temp);(path/"test.c").write_text(fixture.replace('/* PRODUCTION */',production))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True,timeout=10)
print('Stream watchdog failure, admission, heartbeat ownership and stale stop tests passed')
