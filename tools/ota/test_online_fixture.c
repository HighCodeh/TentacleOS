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

#include <assert.h>
#include <errno.h>
#include <unistd.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#define CC_SHA256_CTX SHA256_CTX
#define CC_SHA256_Init SHA256_Init
#define CC_SHA256_Update SHA256_Update
#define CC_SHA256_Final SHA256_Final
#define CC_SHA256 SHA256
#endif
#include "cJSON.h"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NO_MEM 0x101
#define OTA_ONLINE_URL_SIZE 224
#define OTA_ONLINE_MESSAGE_SIZE 112
#define SPI_ID_SYSTEM_HTTP_BEGIN 1
#define SPI_ID_SYSTEM_HTTP_READ 2
#define SPI_ID_SYSTEM_HTTP_CLOSE 3
#define OTA_ONLINE_CHECK 0
#define OTA_ONLINE_CHECKING 0
#define OTA_ONLINE_DOWNLOADING 1
#define OTA_ONLINE_MIGRATING 2
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(tag, ...) do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#define pdMS_TO_TICKS(x) (x)
#define PSA_SUCCESS 0
#define PSA_ALG_SHA_256 1
#define PSA_HASH_OPERATION_INIT {0}
#define ESP_IMAGE_HEADER_MAGIC 0xE9
#define ESP_APP_DESC_MAGIC_WORD 0xABCD5432
#define ESP_CHIP_ID_ESP32P4 18
#define ESP_CHIP_ID_ESP32C5 23
typedef int esp_err_t;
typedef int spi_id_t;
typedef struct {unsigned length;} spi_header_t;
typedef struct {uint8_t magic; uint16_t chip_id;} esp_image_header_t;
typedef struct {uint32_t magic_word; uint8_t app_elf_sha256[32];} esp_app_desc_t;
typedef struct {uint32_t start, length;} esp_image_segment_header_t;
typedef CC_SHA256_CTX psa_hash_operation_t;
static int psa_crypto_init(void) {return 0;}
static int psa_hash_setup(psa_hash_operation_t *c,int alg) {(void)alg;return CC_SHA256_Init(c)?0:-1;}
static int psa_hash_update(psa_hash_operation_t *c,const void *p,size_t n) {return CC_SHA256_Update(c,p,n)?0:-1;}
static int psa_hash_finish(psa_hash_operation_t *c,void *p,size_t n,size_t *written) {assert(n==32);*written=32;return CC_SHA256_Final(p,c)?0:-1;}
static int psa_hash_abort(psa_hash_operation_t *c) {(void)c;return 0;}
/* WIRE */
/* DEFINITIONS */
static char s_server[224]="http://127.0.0.1:8080";
static int s_action;
static bool mounted;
static bool vfs_sdcard_is_mounted(void) {return mounted;}
static atomic_bool s_cancel;
static ota_online_image_t s_images[2];
static const char *s_paths[2]={"p4.part","c5.part"};
static bool fail_alloc;
static void *heap_caps_malloc(size_t n,int caps) {assert(caps==3);return fail_alloc?NULL:malloc(n);}
static int64_t clock_us;
static int64_t esp_timer_get_time(void) {return clock_us;}
static void vTaskDelay(unsigned n) {clock_us+=(int64_t)n*1000;}
static unsigned last_count,last_total;
static const char *last_message;
static void publish(int state,uint32_t count,uint32_t total,const char *message) {
  (void)state;last_message=message;last_count=count;last_total=total;
}
static spi_http_begin_t request;
static uint8_t body[1024];
static unsigned body_size, reads, closes, scenario;
static esp_err_t spi_bridge_send_command(int command,const void *input,size_t size,
                                         spi_header_t *header,void *output,size_t capacity,int timeout) {
  assert(timeout==ONLINE_RPC_MS);
  if(command==SPI_ID_SYSTEM_HTTP_BEGIN) {
    assert(size==sizeof(request)); memcpy(&request,input,size);reads=0;return ESP_OK;
  }
  if(command==SPI_ID_SYSTEM_HTTP_CLOSE) {closes++;return ESP_OK;}
  assert(command==SPI_ID_SYSTEM_HTTP_READ && size==sizeof(spi_http_read_t));
  const spi_http_read_t *read=input;
  assert(read->token==request.token && read->offset<=body_size);
  ++reads;
  if(scenario==1 && reads==2) {clock_us+=1000;return ESP_ERR_TIMEOUT;}
  if(scenario==2) {clock_us+=ONLINE_STALL_US;return ESP_ERR_TIMEOUT;}
  spi_http_reply_t reply={.token=read->token,.offset=read->offset,.total=body_size};
  reply.length=body_size-read->offset;
  if(reply.length>SPI_HTTP_DATA_SIZE)reply.length=SPI_HTTP_DATA_SIZE;
  memcpy(reply.data,body+read->offset,reply.length);
  if(read->offset+reply.length==body_size)reply.flags=SPI_HTTP_FLAG_DONE;
  if(scenario==3)reply.total=request.limit+1;
  if(scenario==4)reply.token++;
  if(scenario==5)reply.error=ESP_FAIL;
  if(scenario==6)reply.data[0]=0;
  if(scenario==7)atomic_store(&s_cancel,true);
  assert(capacity==sizeof(reply));memcpy(output,&reply,sizeof(reply));header->length=sizeof(reply);
  return ESP_OK;
}
static uint32_t esp_random(void) {return 45;}
typedef struct {
 bool valid,voltage_valid;
 int64_t sampled_at_us;
 uint16_t battery_voltage_mv;
 struct {bool adc_valid,power_good,vbus_good,otg_enabled;} charger;
} battery_charge_snapshot_t;
static battery_charge_snapshot_t power;
static bool battery_service_get_charge(battery_charge_snapshot_t *out) {*out=power;return power.valid;}
static bool fail_rename;
static bool fail_unlink;
static int fat_rename(const char *src, const char *dst) {
  if (fail_rename) {errno=EIO;return -1;}
  if (access(src,F_OK)!=0) return -1;
  if (access(dst,F_OK)==0) {errno=EEXIST;return -1;}
  return rename(src,dst);
}
static int fat_unlink(const char *path) {
  if (fail_unlink) {errno=EACCES;return -1;}
  return unlink(path);
}
#define rename fat_rename
#define unlink fat_unlink
/* HELPERS */
int main(void) {
  FILE *staged=fopen("source","wb");assert(staged);fputs("new",staged);assert(fclose(staged)==0);
  FILE *old=fopen("destination","wb");assert(old);fputs("old",old);assert(fclose(old)==0);
  fail_unlink=true;
  assert(prepare_installer_file("source","destination")==ESP_FAIL);
  assert(access("source",F_OK)==0&&access("destination",F_OK)==0);
  fail_unlink=false;fail_rename=true;
  assert(prepare_installer_file("source","destination")==ESP_FAIL);
  fail_rename=false;
  assert(prepare_installer_file("source","destination")==ESP_OK);
  old=fopen("destination","rb");assert(old);assert(fgetc(old)=='n');fclose(old);
  assert(prepare_installer_file("missing","destination")==ESP_FAIL);
  assert(access("destination",F_OK)==0);
  assert(prepare_installer_file("destination","fresh")==ESP_OK);
  remove("fresh");

  int order = 0;
  assert(compare_release("1.10.0", "1.9.9", &order) == ESP_OK && order > 0);
  assert(compare_release("2.0.0", "1.99.99", &order) == ESP_OK && order > 0);
  assert(compare_release("1.5.0", "1.5.0", &order) == ESP_OK && order == 0);
  assert(compare_release("1.4.99", "1.5.0", &order) == ESP_OK && order < 0);
  assert(compare_release("1.5", "1.5.0", &order) == ESP_ERR_INVALID_RESPONSE);
  assert(compare_release("1.05.0", "1.5.0", &order) == ESP_ERR_INVALID_RESPONSE);
  assert(compare_release("999999999999.0.0", "1.5.0", &order) == ESP_ERR_INVALID_RESPONSE);

  char origin[OTA_ONLINE_URL_SIZE];
  const char *valid[][2] = {
    {"10.110.232.192:8080", "http://10.110.232.192:8080"},
    {" OTA.Highboy.com.br/ ", "https://ota.highboy.com.br"},
    {"localhost", "http://localhost"}, {"mac.local:8080", "http://mac.local:8080"},
    {"172.16.0.1", "http://172.16.0.1"}, {"172.32.0.1", "https://172.32.0.1"},
    {"192.168.0.1", "http://192.168.0.1"}, {"8.8.8.8", "https://8.8.8.8"},
    {"https://10.0.0.1", "https://10.0.0.1"},
    {"http://ota.highboy.com.br", "http://ota.highboy.com.br"},
  };
  for (size_t i=0;i<sizeof(valid)/sizeof(valid[0]);i++) {
    assert(ota_online_normalize_server(valid[i][0],origin,sizeof(origin))==ESP_OK);
    assert(strcmp(origin,valid[i][1])==0);
  }
  const char *invalid[] = {"", " ", ":8080", "host:0", "host:65536", "host:abc",
    "host:12:34", "host/path", "user@host", "host?x", "host#x", "-host", "host-",
    "host..com", "256.1.1.1", "1.2.3", "host name", "host\nname"};
  for (size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++)
    assert(ota_online_normalize_server(invalid[i],origin,sizeof(origin))==ESP_ERR_INVALID_ARG);
  assert(ota_online_normalize_server(NULL,origin,sizeof(origin))==ESP_ERR_INVALID_ARG);
  assert(ota_online_normalize_server("host",origin,4)==ESP_ERR_INVALID_ARG);

  mounted=false;s_action=OTA_ONLINE_CHECK;assert(prepare_storage()==ESP_OK);
  for(s_action=1;s_action<=3;s_action++) {
    mounted=false;assert(prepare_storage()==ESP_ERR_INVALID_STATE);
    assert(strstr(last_message,"microSD unavailable"));
    mounted=true;assert(prepare_storage()==ESP_OK);
  }
  s_action=OTA_ONLINE_CHECK;
  clock_us=6000000;
  power=(battery_charge_snapshot_t){.valid=true,.voltage_valid=true,.sampled_at_us=6000000,
     .battery_voltage_mv=3700,.charger={true,true,true,false}};
  assert(migration_power()==ESP_OK);
  power.battery_voltage_mv=3699;assert(migration_power()!=ESP_OK);power.battery_voltage_mv=3700;
  power.charger.otg_enabled=true;assert(migration_power()!=ESP_OK);power.charger.otg_enabled=false;
  power.charger.power_good=false;assert(migration_power()!=ESP_OK);power.charger.power_good=true;
  power.charger.vbus_good=false;assert(migration_power()!=ESP_OK);power.charger.vbus_good=true;
  power.sampled_at_us=0;assert(migration_power()!=ESP_OK);power.sampled_at_us=7000000;assert(migration_power()!=ESP_OK);
  power.sampled_at_us=6000000;power.voltage_valid=false;assert(migration_power()!=ESP_OK);
  char url[224];assert(make_url("/1.5.0/p4/firmware.bin",url));
  assert(!make_url("//evil/file",url));assert(!make_url("/../secret",url));
  assert(!make_url("/bad\\path",url));assert(!make_url("/x\r\ny",url));assert(!make_url(NULL,url));
  assert(parse_json("{\"x\":1}garbage")==NULL);
  assert(parse_json("[[[[[[[[[0]]]]]]]]]")==NULL);
  cJSON *json=parse_json("{\"x\":1,\"x\":2}");assert(json&&!unique_keys(json,0));cJSON_Delete(json);
  json=parse_json("{\"n\":1,\"sha\":\"0000000000000000000000000000000000000000000000000000000000000000\"}");
  uint8_t hash[32];assert(json&&unique_keys(json,0)&&number_equals(json,"n",1));
  assert(hash_field(json,"sha",hash));assert(!hash_field(json,"missing",hash));cJSON_Delete(json);
  memset(body,'a',sizeof(body));body_size=sizeof(body);
  for(scenario=0;scenario<8;scenario++) {
    atomic_store(&s_cancel,false);clock_us=0;unsigned previous=closes;
    char output[1025]={0};esp_err_t error=fetch(s_server,1024,NULL,output,"test");
    assert(closes==previous+1);
    if(scenario<2) {assert(error==ESP_OK);assert(last_count==1024&&last_total==1024);assert(!memcmp(output,body,1024));}
    else assert(error!=ESP_OK);
  }
  atomic_store(&s_cancel,false);
  esp_image_header_t header={.magic=ESP_IMAGE_HEADER_MAGIC,.chip_id=ESP_CHIP_ID_ESP32P4};
  esp_image_segment_header_t segment={0};esp_app_desc_t app={.magic_word=ESP_APP_DESC_MAGIC_WORD};
  uint8_t image[1024]={0};memcpy(image,&header,sizeof(header));
  memcpy(image+sizeof(header),&segment,sizeof(segment));
  memcpy(image+sizeof(header)+sizeof(segment),&app,sizeof(app));
  FILE *file=fopen(s_paths[0],"wb");assert(file);assert(fwrite(image,1,sizeof(image),file)==sizeof(image));assert(!fclose(file));
  s_images[0].size=sizeof(image);CC_SHA256(image,sizeof(image),s_images[0].sha);
  assert(verify_image(0)==ESP_OK);
  fail_alloc=true;assert(verify_image(0)==ESP_ERR_NO_MEM);fail_alloc=false;
  s_images[0].size--;assert(verify_image(0)!=ESP_OK);s_images[0].size++;
  file=fopen(s_paths[0],"r+b");assert(file);fseek(file,100,SEEK_SET);fputc(77,file);fclose(file);
  assert(verify_image(0)!=ESP_OK);remove(s_paths[0]);assert(verify_image(0)==ESP_ERR_NOT_FOUND);
  puts("PASS: OTA URL/JSON bounds, duplicate keys, SPI retry/cancel/truncation, SHA mismatch and PSRAM failure");
}
