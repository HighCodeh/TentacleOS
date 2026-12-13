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

"""Exercise the C5 WebUI queues, ownership and HTTP admission using production functions."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/host_link/host_web.c").read_text()

def function(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]

fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
typedef void *SemaphoreHandle_t;
typedef void *httpd_handle_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_SIZE 3
#define ESP_ERR_TIMEOUT 4
#define SPI_MAX_PAYLOAD 255
#define SPI_RESP_STATUS_SIZE 1
#define SPI_HOST_WEB_FRAME_MAX 4096
#define SPI_HOST_WEB_PORT 80
#define SPI_HOST_WEB_IP_LEN 16
#define SPI_HOST_WEB_CHUNK_MAX (SPI_MAX_PAYLOAD-sizeof(spi_host_web_chunk_t))
#define pdTRUE 1
#define pdMS_TO_TICKS(value) (value)
#define xSemaphoreTake(lock,wait) ((void)(lock),(void)(wait),!fail_lock)
static bool fail_lock;
#define SPI_STATUS_OK 0
#define SPI_STATUS_BUSY 1
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_INVALID_ARG 3
#define xSemaphoreGive(lock) ((void)(lock))
typedef struct {uint32_t session;uint16_t offset,total;} __attribute__((packed)) spi_host_web_chunk_t;
typedef struct {uint32_t session;uint8_t running,connected,authenticated,tx_credits;char address[16];} spi_host_web_status_t;
typedef struct {uint32_t session;uint8_t authenticated;} spi_host_web_poll_t;
typedef struct {const char *host,*origin,*auth,*uri;} httpd_req_t;
static const uint8_t html_asset[]={31,139,1},js_asset[]={31,139,2,3},css_asset[]={31,139,4,5,6};
static const uint8_t *companion_html_start=html_asset,*companion_html_end=html_asset+sizeof(html_asset);
static const uint8_t *companion_js_start=js_asset,*companion_js_end=js_asset+sizeof(js_asset);
static const uint8_t *companion_css_start=css_asset,*companion_css_end=css_asset+sizeof(css_asset);
static const char *response_type,*response_status,*response_body;
static size_t response_length;
static bool is_gzip;
#define HTTPD_RESP_USE_STRLEN (-1)
static void httpd_resp_set_status(httpd_req_t *request,const char *status){(void)request;response_status=status;}
static void httpd_resp_set_type(httpd_req_t *request,const char *type){(void)request;response_type=type;}
static void httpd_resp_set_hdr(httpd_req_t *request,const char *name,const char *value){
  (void)request;if(!strcmp(name,"Content-Encoding")){assert(!strcmp(value,"gzip"));is_gzip=true;}
}
static int64_t now,send_duration;
static unsigned slow_logs,last_suppressed;
static int send_error;
static void slow_log(const char *tag,const char *fmt,const char *route,long long elapsed,unsigned length,unsigned error,unsigned long suppressed){(void)tag;(void)fmt;(void)length;(void)error;assert(!strcmp(route,"rx")||!strcmp(route,"tx")||!strcmp(route,"control"));assert(elapsed>=250000);slow_logs++;last_suppressed=suppressed;}
#define TAG "test"
#define ESP_LOGW slow_log
static int httpd_resp_send(httpd_req_t *request,const char *data,int length){
  (void)request;response_body=data;response_length=length<0?strlen(data):(size_t)length;now+=send_duration;return send_error;
}
static int64_t esp_timer_get_time(void){return now;}
static const char *header(httpd_req_t *request,const char *name){
  if(!strcmp(name,"Host"))return request->host;
  if(!strcmp(name,"Origin"))return request->origin;
  if(!strcmp(name,"Authorization"))return request->auth;
  return NULL;
}
static size_t httpd_req_get_hdr_value_len(httpd_req_t *request,const char *name){
  const char *value=header(request,name);return value?strlen(value):0;
}
static int httpd_req_get_hdr_value_str(httpd_req_t *request,const char *name,char *out,size_t capacity){
  const char *value=header(request,name);
  if(!value||strlen(value)>=capacity)return 1;
  strcpy(out,value);return 0;
}
"""
tests = r"""
static void reset(void){
  memset(s_buffers,0,sizeof(*s_buffers));
  disconnect_locked();s_session=9;s_is_running=s_is_connected=true;
  now=s_last_http_us=s_last_bridge_us=s_opened_us=100;
}
int main(void){
 httpd_req_t diagnostic={.uri="/api/companion/rx"};
 now=0;send_duration=249999;assert(send_response(&diagnostic,NULL,0)==ESP_OK);assert(slow_logs==0);
 send_duration=250000;assert(send_response(&diagnostic,NULL,0)==ESP_OK);assert(slow_logs==1);
 diagnostic.uri="/api/companion/tx";assert(send_response(&diagnostic,NULL,0)==ESP_OK);assert(slow_logs==1&&s_suppressed_slow_sends==1);
 now=s_next_slow_send_log_us;send_error=ESP_ERR_TIMEOUT;assert(send_response(&diagnostic,NULL,0)==ESP_ERR_TIMEOUT);assert(slow_logs==2&&last_suppressed==1&&s_suppressed_slow_sends==0);
 send_error=ESP_OK;send_duration=0;

  s_buffers=calloc(1,sizeof(*s_buffers));assert(s_buffers);s_lock=(void*)1;
  (void)s_server;
  reset();
  uint8_t chunk[SPI_MAX_PAYLOAD];
  for(size_t offset=0;offset<SPI_HOST_WEB_FRAME_MAX;){
    size_t n=SPI_HOST_WEB_FRAME_MAX-offset;if(n>SPI_HOST_WEB_CHUNK_MAX)n=SPI_HOST_WEB_CHUNK_MAX;
    spi_host_web_chunk_t hdr={9,offset,SPI_HOST_WEB_FRAME_MAX};
    memcpy(chunk,&hdr,sizeof(hdr));memset(chunk+sizeof(hdr),0x5a,n);
    assert(host_web_push(chunk,sizeof(hdr)+n)==ESP_OK);offset+=n;
  }
  assert(s_output_count==1&&s_buffers->output[0].length==SPI_HOST_WEB_FRAME_MAX);
  for(size_t i=0;i<SPI_HOST_WEB_FRAME_MAX;i++)assert(s_buffers->output[0].data[i]==0x5a);
  spi_host_web_chunk_t hdr={8,0,1};memcpy(chunk,&hdr,sizeof(hdr));chunk[sizeof(hdr)]=1;
  assert(host_web_push(chunk,sizeof(hdr)+1)==ESP_ERR_INVALID_STATE&&s_is_connected);
  hdr.session=9;memcpy(chunk,&hdr,sizeof(hdr));
  for(unsigned i=1;i<WEB_QUEUE_DEPTH;i++)assert(host_web_push(chunk,sizeof(hdr)+1)==ESP_OK);
  spi_host_web_status_t credits;
  host_web_status(NULL,&credits);assert(credits.tx_credits==0);
  s_output_count--;
  host_web_status(NULL,&credits);assert(credits.tx_credits==1);
  assert(host_web_push(chunk,sizeof(hdr)+1)==ESP_OK);
  assert(host_web_push(chunk,sizeof(hdr)+1)!=ESP_OK&&!s_is_connected&&!s_output_count);
  reset();hdr=(spi_host_web_chunk_t){9,1,2};memcpy(chunk,&hdr,sizeof(hdr));
  assert(host_web_push(chunk,sizeof(hdr)+1)!=ESP_OK&&!s_is_connected);
  const uint16_t ingress_sizes[]={1,245,246,247,248,492,493,WEB_RX_SIZE};
  uint8_t length;
  for(size_t test_index=0;test_index<sizeof(ingress_sizes)/sizeof(ingress_sizes[0]);test_index++){
    reset();s_input_count=1;s_buffers->input[0].length=ingress_sizes[test_index];
    memset(s_buffers->input[0].data,0x39,WEB_RX_SIZE);
    size_t offset=0;
    while(s_input_count){
      assert(host_web_pull(9,chunk,&length)==ESP_OK);
      assert(length+SPI_RESP_STATUS_SIZE<=SPI_MAX_PAYLOAD);
      if(ingress_sizes[test_index]-offset>=246)assert(length==SPI_MAX_PAYLOAD-SPI_RESP_STATUS_SIZE);
      memcpy(&hdr,chunk,sizeof(hdr));
      assert(hdr.offset==offset&&hdr.total==ingress_sizes[test_index]&&hdr.session==9);
      for(size_t i=sizeof(hdr);i<length;i++)assert(chunk[i]==0x39);
      offset+=length-sizeof(hdr);
    }
    assert(offset==ingress_sizes[test_index]);
    assert(host_web_pull(9,chunk,&length)==ESP_OK&&length==0);
    assert(host_web_pull(8,chunk,&length)!=ESP_OK);
  }
  strcpy(s_address,"192.168.4.1");
  httpd_req_t request={"192.168.4.1","http://192.168.4.1",NULL,"/"};
  const char *routes[]={"/","/app.js","/app.css"};
  const char *types[]={"text/html; charset=utf-8","text/javascript; charset=utf-8","text/css; charset=utf-8"};
  const uint8_t *assets[]={html_asset,js_asset,css_asset};
  const size_t sizes[]={sizeof(html_asset),sizeof(js_asset),sizeof(css_asset)};
  for(unsigned i=0;i<3;i++){
    request.uri=routes[i];is_gzip=false;
    assert(serve_asset(&request)==ESP_OK&&is_gzip&&!strcmp(response_type,types[i]));
    assert(response_body==(const char*)assets[i]&&response_length==sizes[i]);
  }
  request.origin="https://evil.example";is_gzip=false;
  assert(serve_asset(&request)==ESP_OK&&!is_gzip&&!strcmp(response_status,"403 Forbidden"));
  assert(!strcmp(response_body,"Invalid origin"));request.origin="http://192.168.4.1";
  assert(trusted_origin(&request));request.origin="https://evil.example";assert(!trusted_origin(&request));
  request.origin=NULL;request.host="evil.example";assert(!trusted_origin(&request));
  request.host="192.168.4.1:80";assert(trusted_origin(&request));
  memset(s_token,'a',WEB_TOKEN_HEX_SIZE-1);s_token[WEB_TOKEN_HEX_SIZE-1]=0;
  request.auth="Bearer aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";assert(authorize_locked(&request));
  request.auth="Bearer baaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";assert(!authorize_locked(&request));
  now+=WEB_PAIR_US+1;s_last_bridge_us=s_last_http_us=now;expire_locked();assert(!s_is_connected);
  reset();s_is_authenticated=true;now+=WEB_PAIR_US+1;s_last_bridge_us=s_last_http_us=now;
  expire_locked();assert(s_is_connected);
  spi_host_web_poll_t poll={8,0};spi_host_web_status_t status;
  assert(host_web_status(&poll,&status)==ESP_OK);assert(status.authenticated);
  spi_host_web_status_t previous=status;int64_t last_bridge=s_last_bridge_us;
  fail_lock=true;now++;
  assert(host_web_status(&poll,&status)==ESP_ERR_TIMEOUT);
  assert(!memcmp(&status,&previous,sizeof(status))&&s_is_connected&&s_is_authenticated);
  assert(s_last_bridge_us==last_bridge);
  uint8_t response[sizeof(status)];memset(response,0xA5,sizeof(response));uint8_t response_length=99;
  assert(dispatch_status((uint8_t*)&poll,sizeof(poll),response,&response_length)==SPI_STATUS_BUSY&&response_length==0);
  for(size_t i=0;i<sizeof(response);i++)assert(response[i]==0xA5);
  fail_lock=false;
  assert(dispatch_status((uint8_t*)&poll,sizeof(poll),response,&response_length)==SPI_STATUS_OK);
  assert(response_length==sizeof(status)&&s_is_connected&&s_is_authenticated&&s_last_bridge_us==now);
  assert(host_web_status(&poll,NULL)==ESP_ERR_INVALID_ARG);

  now+=WEB_IDLE_US+1;expire_locked();assert(!s_is_connected);
  free(s_buffers);return 0;
}
"""
macros = source[source.index("#define WEB_QUEUE_DEPTH"):source.index("extern const uint8_t")]
state = source[source.index("typedef struct {"):source.index("static bool take_lock(void);")]
names = ["static bool take_lock(void) {", "static void disconnect_locked(void) {",
         "static void expire_locked(void) {", "esp_err_t host_web_status(",
         "esp_err_t host_web_push(", "esp_err_t host_web_pull(",
         "static bool trusted_origin(httpd_req_t *request) {",
         "static bool authorize_locked(httpd_req_t *request) {",
         "static esp_err_t send_response(httpd_req_t *request, const char *data, size_t length) {",
         "static esp_err_t reply(httpd_req_t *request, const char *status, const char *body) {",
         "static esp_err_t serve_asset(httpd_req_t *request) {"]
dispatcher = (ROOT / "firmware_c5/components/Service/spi_bridge/bt_dispatcher.c").read_text()
start = dispatcher.index("    case SPI_ID_HOST_WEB_STATUS: {")
end = dispatcher.index("    case SPI_ID_HOST_WEB_TX:", start)
body = dispatcher[start:end].split("{", 1)[1].rsplit("}", 1)[0]
dispatch_status = "static uint8_t dispatch_status(const uint8_t *payload,uint8_t len,uint8_t *out_resp_payload,uint8_t *out_resp_len){" + body + "}\n"
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "test.c").write_text(source.split("#include")[0] + fixture + macros + state + "\n".join(function(name) for name in names) + dispatch_status + tests)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("WebUI embedded gzip assets, queue bounds, stale sessions, overflow, token/origin and expiry tests passed.")
