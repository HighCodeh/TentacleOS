// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include "qm_test_hal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../firmware_c5/components/Service/spi_bridge/quartermaster_upload_http.c"
static int64_t clock_us;
static bool connected=true,fail_alloc,fail_task,fail_tls,fail_write,fail_read,incomplete,no_data,cancel_transfer,ota_active;
static unsigned response_code,mode,steps,expected_length,written,read_at,cleanups,header_count;
static char body[8192],reply_body[4200];
static qm_test_http_client_t http_client;
static void (*pending_worker)(void *);
static void *pending_argument;
static uint32_t token=100;
static uint8_t command(spi_id_t op,const void *data,size_t size){uint8_t out[254],length;return quartermaster_upload_http_dispatch(op,data,(uint8_t)size,out,&length);}
int64_t esp_timer_get_time(void){return clock_us;}
void *heap_caps_calloc(size_t n,size_t width,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return fail_alloc?NULL:calloc(n,width);}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int priority,void *handle,int core,unsigned caps){
 (void)name;(void)handle;assert(stack==8192&&priority==SYS_PRIO_BACKGROUND_LO&&core==SYS_CORE_MAIN&&(caps&MALLOC_CAP_SPIRAM));
 pending_worker=fn;pending_argument=arg;return fail_task?0:pdPASS;
}
void vTaskDeleteWithCaps(void *arg){assert(!arg);}
bool wifi_service_is_connected(void){return connected;}
bool ota_http_is_active(void){return ota_active;}
bool ota_migration_rpc_is_active(void){return false;}
void ota_service_get_status(spi_ota_status_t *out){memset(out,0,sizeof(*out));}
void esp_crt_bundle_attach(void){}
int mbedtls_base64_encode(unsigned char *out,size_t capacity,size_t *length,const unsigned char *in,size_t n){
 assert(n==10&&!memcmp(in,"name:token",10));const char *encoded="bmFtZTp0b2tlbg==";assert(capacity>strlen(encoded));strcpy((char*)out,encoded);*length=strlen(encoded);return 0;
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config){
 assert(!strcmp(config->url,qm_upload_url(mode))&&config->method==HTTP_METHOD_POST&&config->disable_auto_redirect&&config->crt_bundle_attach==esp_crt_bundle_attach&&config->timeout_ms==5000);return &http_client;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t client,const char *name,const char *value){
 assert(client==&http_client);header_count++;
 if(!strcmp(name,"Authorization"))assert(!strcmp(value,"Basic bmFtZTp0b2tlbg=="));
 if(!strcmp(name,"X-API-Key"))assert(!strcmp(value,"name"));
 if(!strcmp(name,"Content-Type"))assert(!strcmp(value,mode==2?"text/csv":"multipart/form-data; boundary=QuartermasterHighboyCsv"));
 return ESP_OK;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t client,int length){assert(client);expected_length=length;return fail_tls?ESP_FAIL:ESP_OK;}
int esp_http_client_write(esp_http_client_handle_t client,const char *data,int length){
 assert(client&&length>0);if(fail_write)return -1;
 int n=length>17?17:length;assert(written+(unsigned)n<sizeof(body));memcpy(body+written,data,n);written+=n;body[written]=0;
 return n;
}
int esp_http_client_fetch_headers(esp_http_client_handle_t client){assert(client&&written==expected_length);return strlen(reply_body);}
int esp_http_client_get_status_code(esp_http_client_handle_t client){assert(client);return response_code;}
int esp_http_client_read(esp_http_client_handle_t client,char *out,int capacity){
 assert(client);if(fail_read)return -1;unsigned n=(unsigned)strlen(reply_body)-read_at;if(n>19)n=19;if(n>(unsigned)capacity)n=capacity;memcpy(out,reply_body+read_at,n);read_at+=n;return n;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client){assert(client);return !incomplete&&read_at==strlen(reply_body);}
void esp_http_client_cleanup(esp_http_client_handle_t client){assert(client);cleanups++;}
static void feed(void){
 qm_upload_chunk_t chunk={.token=token,.offset=s_status.accepted,.length=QM_UPLOAD_CHUNK};
 if(chunk.length>s_job->request.bytes-chunk.offset)chunk.length=s_job->request.bytes-chunk.offset;
 memset(chunk.data,'x',chunk.length);
 assert(command(SPI_ID_QM_UPLOAD_DATA,&chunk,sizeof(chunk))==SPI_STATUS_OK);
 assert(command(SPI_ID_QM_UPLOAD_DATA,&chunk,sizeof(chunk))==SPI_STATUS_OK);
 chunk.data[0]='y';assert(command(SPI_ID_QM_UPLOAD_DATA,&chunk,sizeof(chunk))==SPI_STATUS_INVALID_ARG);chunk.data[0]='x';
 if(s_status.accepted<s_job->request.bytes){chunk.offset=s_status.accepted;chunk.length=1;assert(command(SPI_ID_QM_UPLOAD_DATA,&chunk,sizeof(chunk))==SPI_STATUS_BUSY);}
}
void vTaskDelay(uint32_t delay){
 clock_us+=(int64_t)delay*1000;assert(++steps<20000);
 if(qm_upload_finished(s_status.state)){assert(command(SPI_ID_QM_UPLOAD_CANCEL,&token,sizeof(token))==SPI_STATUS_OK);return;}
 if(cancel_transfer){assert(command(SPI_ID_QM_UPLOAD_CANCEL,&token,sizeof(token))==SPI_STATUS_OK);return;}
 if(no_data){clock_us+=31000000;return;}
 if(s_status.state==QM_UPLOAD_SENDING&&!s_job->pending&&s_status.accepted<s_job->request.bytes)feed();
}
static void reset(unsigned site){
 assert(!s_job&&!s_status.active);mode=site;token++;clock_us+=1000000;steps=expected_length=written=read_at=cleanups=header_count=0;
 connected=true;fail_alloc=fail_task=fail_tls=fail_write=fail_read=incomplete=no_data=cancel_transfer=ota_active=false;
 response_code=200;body[0]=0;strcpy(reply_body,site==0?"{\"success\":true}":site==1?"{\"ok\":true,\"job_id\":\"fixture-1\"}":"{\"accepted\":true,\"item_count\":3}");
}
static void begin(void){
 qm_upload_begin_t request={.token=token,.file_id=0x1234,.bytes=1025,.site=mode};
 assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_OK);
 assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_OK);
 request.token++;assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_BUSY);
 assert(command(SPI_ID_QM_UPLOAD_OPEN,&token,sizeof(token))==SPI_STATUS_INVALID_ARG);
 qm_upload_chunk_t key={.token=token,.length=4};memcpy(key.data,"name",4);
 assert(command(SPI_ID_QM_UPLOAD_KEY,&key,sizeof(key))==SPI_STATUS_OK);
 assert(command(SPI_ID_QM_UPLOAD_KEY,&key,sizeof(key))==SPI_STATUS_OK);
 key.offset=255;key.length=2;assert(command(SPI_ID_QM_UPLOAD_KEY,&key,sizeof(key))==SPI_STATUS_INVALID_ARG);
 if(mode==0){key.offset=0;key.field=1;key.length=5;memcpy(key.data,"token",5);assert(command(SPI_ID_QM_UPLOAD_KEY,&key,sizeof(key))==SPI_STATUS_OK);}
 assert(command(SPI_ID_QM_UPLOAD_OPEN,&token,sizeof(token))==SPI_STATUS_OK);
 assert(command(SPI_ID_QM_UPLOAD_KEY,&key,sizeof(key))==SPI_STATUS_INVALID_ARG);
}
static void run(void){assert(pending_worker);pending_worker(pending_argument);assert(!s_job&&!quartermaster_upload_http_active());}
int main(void){
 for(unsigned site=0;site<3;site++){
  reset(site);begin();run();assert(s_status.state==QM_UPLOAD_ACCEPTED&&s_status.sent==1025&&s_status.accepted==1025&&cleanups==1);
  assert(header_count==(site==2?4:3));assert(!strstr(body,"name")||site!=2);assert(!strstr(body,"token"));
  if(site==2)assert(written==1025);else{assert(strstr(body,"name=\"file\"")&&strstr(body,"quartermaster-00001234.csv")&&written>1025);}
 }
 reset(0);connected=false;begin();run();assert(s_status.error==QM_UPLOAD_NETWORK&&cleanups==0);
 reset(0);fail_tls=true;begin();run();assert(s_status.error==QM_UPLOAD_CONNECTION&&written==0&&cleanups==1);
 reset(0);fail_write=true;begin();run();assert(s_status.state==QM_UPLOAD_FAILED&&cleanups==1);
 reset(0);fail_read=true;begin();run();assert(s_status.error==QM_UPLOAD_UNCERTAIN);
 reset(1);response_code=401;begin();run();assert(s_status.error==QM_UPLOAD_AUTH);
 reset(1);response_code=429;begin();run();assert(s_status.error==QM_UPLOAD_RATE);
 reset(1);strcpy(reply_body,"<html>error</html>");begin();run();assert(s_status.error==QM_UPLOAD_REPLY);
 reset(1);incomplete=true;begin();run();assert(s_status.error==QM_UPLOAD_REPLY);
 reset(2);no_data=true;begin();run();assert(s_status.state==QM_UPLOAD_CANCELLED&&cleanups==1);
 reset(2);cancel_transfer=true;begin();run();assert(s_status.state==QM_UPLOAD_CANCELLED&&cleanups==1);
 reset(0);qm_upload_begin_t request={.token=token,.bytes=20,.site=0};
 fail_alloc=true;assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_ERROR&&!s_job);
 fail_alloc=false;fail_task=true;assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_ERROR&&!s_job);
 fail_task=false;ota_active=true;assert(command(SPI_ID_QM_UPLOAD_BEGIN,&request,sizeof(request))==SPI_STATUS_BUSY&&!s_job);
 puts("PASS: production HTTPS sender/dispatcher, fixed verified-TLS URLs, multipart/raw bodies, partial writes, replay/busy/offsets, three receipts, errors, cancellation, lease and allocation cleanup");
 return 0;
}
