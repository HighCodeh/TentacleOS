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

"""Exercise actual HTTP start/stop with partial startup and teardown failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_c5/components/Service/host_link/host_web.c').read_text()
def function(signature):
 start=source.index(signature)
 return source[start:source.index("\n}",start)+2]
protocol=(ROOT/'firmware_c5/components/Service/spi_bridge/include/spi_protocol.h').read_text()
frame_limit=next(line for line in protocol.splitlines() if line.startswith('#define SPI_HOST_WEB_FRAME_MAX '))
definitions=source[source.index('#define WEB_QUEUE_DEPTH '):source.index('extern const uint8_t companion_html_start')]
buffer_types=source[source.index('typedef struct {'):source.index('static SemaphoreHandle_t s_lock;')]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef uint16_t spi_id_t;
#define SPI_ID_WIFI_STOP 0x116
#define SPI_ID_WIFI_SET_AP 0x114
#define SPI_ID_WIFI_SAVE_AP_CONFIG 0x117
#define SPI_ID_WIFI_SET_AP_PASSWORD 0x119
#define SPI_ID_WIFI_SET_AP_MAX_CONN 0x11a
#define SPI_ID_WIFI_SET_AP_IP 0x11b
#define SPI_ID_WIFI_SET_ENABLED 0x118
#define SPI_ID_WIFI_APP_EVIL_TWIN 0x126
#define SPI_ID_WIFI_EVIL_TWIN_TEMPLATE 0x141
#define SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN 0x1a0
#define SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK 0x1a1
#define SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR 0x1a2
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 1
#define ESP_ERR_TIMEOUT 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define SYS_CORE_MAIN 0
#define SYS_PRIO_SERVICE_LO 4
#define SPI_HOST_WEB_PORT 80
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffU
#define HTTP_GET 0
#define HTTP_POST 1
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(ip) 192U,168U,4U,1U
#define HTTPD_DEFAULT_CONFIG() ((httpd_config_t){0})
typedef struct{unsigned server_port,core_id,task_priority,stack_size,max_uri_handlers,max_open_sockets,recv_wait_timeout,send_wait_timeout;bool lru_purge_enable;}httpd_config_t;
typedef struct{const char *uri;int method;int(*handler)(void);}httpd_uri_t;
typedef struct{struct{uint32_t addr;}ip;}esp_netif_ip_info_t;
typedef int esp_netif_t;
static void *s_lock,*s_server;
__PRODUCTION_BUFFER_TYPES__
static host_web_buffers_t *s_buffers;
static bool s_is_running;
static char s_address[16];
static int64_t s_last_bridge_us;
static bool fail_alloc,fail_ap,fail_http,fail_lock,fail_stop,gatt,ap,fail_ap_stop;
static unsigned route_count,fail_route,live_buffers,server_token,netif_token,mutex_token;
static int serve_asset(void){return 0;}
static int open_session(void){return 0;}
static int receive_frame(void){return 0;}
static int transmit_frame(void){return 0;}
static int close_session(void){return 0;}
static bool take_lock(void){return !fail_lock;}
static void *xSemaphoreCreateMutex(void){return &mutex_token;}
static int xSemaphoreTake(void *lock,unsigned wait){(void)wait;assert(lock);return pdTRUE;}
static void xSemaphoreGive(void *lock){assert(lock);}
static bool host_link_gatt_is_running(void){return gatt;}
static int wifi_service_companion_ap_start(void){if(fail_ap)return ESP_FAIL;ap=true;return ESP_OK;}
static int wifi_service_companion_ap_stop(void){if(fail_ap_stop)return ESP_FAIL;ap=false;return ESP_OK;}
static esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key){assert(!strcmp(key,"WIFI_AP_DEF"));return (esp_netif_t*)&netif_token;}
static int esp_netif_get_ip_info(esp_netif_t *netif,esp_netif_ip_info_t *info){assert(netif);info->ip.addr=1;return ESP_OK;}
static void *heap_caps_calloc(size_t count,size_t size,unsigned caps){assert(caps==3&&count==1&&size==sizeof(host_web_buffers_t)&&size==45108);if(fail_alloc)return NULL;void *p=calloc(count,size);assert(p);live_buffers++;return p;}
static void release(void *p){if(p){assert(live_buffers);live_buffers--;free(p);}}
#define free release
static int httpd_start(void **out,const httpd_config_t *config){assert(config->server_port==80&&config->max_open_sockets==3);assert(config->stack_size==6144&&config->recv_wait_timeout==2&&config->send_wait_timeout==2);assert(config->core_id==SYS_CORE_MAIN&&config->task_priority==SYS_PRIO_SERVICE_LO&&config->lru_purge_enable);if(fail_http)return ESP_FAIL;*out=&server_token;route_count=0;return ESP_OK;}
static int httpd_stop(void *server){assert(server==&server_token);return fail_stop?ESP_FAIL:ESP_OK;}
static int httpd_register_uri_handler(void *server,const httpd_uri_t *route){assert(server&&route->uri&&route->handler);return ++route_count==fail_route?ESP_FAIL:ESP_OK;}
static int64_t esp_timer_get_time(void){return 123;}
static void disconnect_locked(void){}
esp_err_t host_web_stop(void);
"""
fixture=fixture.replace("__PRODUCTION_BUFFER_TYPES__",frame_limit+"\n"+definitions+buffer_types)
tests=r"""
int main(void){
 assert(host_web_wifi_command_allowed(SPI_ID_WIFI_STOP));
 assert(host_web_wifi_command_allowed(SPI_ID_WIFI_APP_EVIL_TWIN));
 assert(host_web_wifi_command_allowed(SPI_ID_WIFI_EVIL_TWIN_TEMPLATE));
 gatt=true;assert(host_web_start()==ESP_ERR_INVALID_STATE&&!live_buffers&&!ap);gatt=false;
 fail_alloc=true;assert(host_web_start()==ESP_ERR_NO_MEM&&!ap&&!live_buffers);fail_alloc=false;
 fail_http=true;assert(host_web_start()==ESP_FAIL&&!ap&&!live_buffers);fail_http=false;
 for(unsigned route=1;route<=7;route++){fail_route=route;assert(host_web_start()==ESP_FAIL&&!ap&&!live_buffers&&!s_server);}fail_route=0;
 fail_route=3;fail_stop=true;assert(host_web_start()==ESP_FAIL&&ap&&live_buffers==1&&s_server);assert(host_web_start()==ESP_FAIL&&live_buffers==1);assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_APP_EVIL_TWIN));assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_EVIL_TWIN_TEMPLATE));fail_stop=false;fail_route=0;
 assert(host_web_start()==ESP_OK&&s_is_running&&ap&&live_buffers==1&&route_count==7);assert(!strcmp(s_address,"192.168.4.1"));assert(host_web_start()==ESP_OK&&live_buffers==1);
 assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_STOP));
 assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_APP_EVIL_TWIN));
 assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_EVIL_TWIN_TEMPLATE));
 assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_SET_ENABLED));
 assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_SET_ENABLED));
 assert(host_web_wifi_command_allowed(0x111));
 assert(host_web_wifi_command_allowed(0x0169));
 fail_lock=true;assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_SET_AP_IP));fail_lock=false;
 fail_stop=true;assert(host_web_stop()==ESP_FAIL&&!s_is_running&&s_server&&live_buffers==1&&ap);assert(!host_web_wifi_command_allowed(SPI_ID_WIFI_APP_EVIL_TWIN));fail_stop=false;assert(host_web_stop()==ESP_OK&&!s_server&&!live_buffers&&!ap);assert(host_web_wifi_command_allowed(SPI_ID_WIFI_APP_EVIL_TWIN));assert(host_web_wifi_command_allowed(SPI_ID_WIFI_EVIL_TWIN_TEMPLATE));
 assert(host_web_start()==ESP_OK);fail_ap_stop=true;assert(host_web_stop()==ESP_FAIL&&!s_server&&!live_buffers&&ap);assert(host_web_start()==ESP_FAIL&&!live_buffers);fail_ap_stop=false;assert(host_web_stop()==ESP_OK&&!ap);
 puts("HTTP 45108-byte PSRAM reservation, current task limits, partial-start cleanup and retry passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(fixture+function('esp_err_t host_web_start(')+function('esp_err_t host_web_stop(')+function('bool host_web_wifi_command_allowed(')+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
