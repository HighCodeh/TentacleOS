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
#include "quartermaster_radio.h"
#include "sdr_spectrum.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../firmware_p4/components/Service/quartermaster/quartermaster_radio.c"
static void (*tasks[2])(void *);
static int failure,delays,leases,reserves,releases,hal_creates,deinits,events,starts,stops;
static uint32_t now_ms;
static bool task_fail,allocation_fail,packet_sent;
static bool console_owner_test;
static sdr_spectrum_config_t receiver;
static void reset(void) {
  memset(tasks,0,sizeof(tasks)); failure=delays=leases=reserves=releases=hal_creates=deinits=events=starts=stops=0;
  now_ms=0;task_fail=allocation_fail=packet_sent=false;
  memset(&s_lora,0,sizeof(s_lora));memset(&s_sdr,0,sizeof(s_sdr));memset(s_active,0,sizeof(s_active));
}
void *heap_caps_calloc(size_t n,size_t size,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return allocation_fail?NULL:calloc(n,size);}
void *heap_caps_malloc(size_t n,unsigned caps){assert(caps&MALLOC_CAP_SPIRAM);return allocation_fail?NULL:malloc(n);}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,uint32_t stack,void *arg,int priority,void *handle,int core,unsigned caps){
 (void)arg;(void)handle;assert(stack==8192&&priority==SYS_PRIO_BACKGROUND&&core==SYS_CORE_RADIO&&(caps&MALLOC_CAP_SPIRAM));
 if(task_fail) return 0;
 tasks[!strcmp(name,"qm_sdr")]=fn;
 return pdPASS;
}
void vTaskDeleteWithCaps(void *p){assert(!p);}
int64_t esp_timer_get_time(void){return (int64_t)now_ms*1000;}
const char *esp_err_to_name(esp_err_t e){(void)e;return "fixture";}
void led_signal_info(void){}void led_signal_warning(void){}void led_signal_error(void){}
esp_err_t power_manager_no_sleep_acquire(void){if(failure==1)return ESP_FAIL;leases++;return ESP_OK;}
void power_manager_no_sleep_release(void){assert(leases>0);leases--;}
esp_err_t lora_session_radio_reserve(void *owner){assert(owner==&s_lora_token);reserves++;return failure==2?ESP_ERR_INVALID_STATE:ESP_OK;}
esp_err_t lora_session_radio_release(void *owner){assert(owner==&s_lora_token);releases++;return ESP_OK;}
esp_err_t sx1262_hal_create(sx1262_hal_t *h){(void)h;hal_creates++;return failure==3?ESP_FAIL:ESP_OK;}
esp_err_t sx1262_hal_destroy(void){return ESP_OK;}
esp_err_t sx1262_init(const sx1262_config_t *c){assert(c->frequency_hz==915000000&&c->tx_power_dbm==0&&c->is_crc_on);return failure==4?ESP_FAIL:ESP_OK;}
esp_err_t sx1262_start(void){return failure==5?ESP_FAIL:ESP_OK;}
esp_err_t sx1262_receive_continuous(void){return failure==6?ESP_FAIL:ESP_OK;}
esp_err_t sx1262_deinit(void){deinits++;assert(quartermaster_radio_owner(false)!=QUARTERMASTER_OWNER_NONE);return failure==7&&deinits==1?ESP_ERR_TIMEOUT:ESP_OK;}
esp_err_t sx1262_get_stats(sx1262_stats_t *s){memset(s,0,sizeof(*s));return ESP_OK;}
esp_err_t sx1262_get_packet(sx1262_packet_t *p){if(packet_sent)return ESP_ERR_NOT_FOUND;packet_sent=true;*p=(sx1262_packet_t){.len=1,.buf={42},.rssi_pkt_dbm=-75,.snr_pkt_db=7};return ESP_OK;}
bool quartermaster_service_radio_event(const qm_radio_event_t *e){assert(e->kind==1||e->kind==2);if(e->kind==1)assert(e->lora.length==1&&e->lora.bytes[0]==42);events++;return true;}
esp_err_t sdr_spectrum_start_config(void *owner,const sdr_spectrum_config_t *config,uint32_t *id){assert(owner==&s_sdr_token&&config->require_r820t2&&config->configure_gain&&config->on_iq);starts++;if(failure==8)return ESP_ERR_INVALID_STATE;receiver=*config;*id=9;return ESP_OK;}
esp_err_t sdr_spectrum_poll(void *owner,uint32_t id,sdr_spectrum_frame_t *f){assert(owner==&s_sdr_token&&id==9);if(failure==10)return ESP_ERR_INVALID_STATE;*f=(sdr_spectrum_frame_t){.state=failure==9?SDR_SPECTRUM_ERROR:SDR_SPECTRUM_RECEIVING,.error=failure==9?ESP_FAIL:ESP_OK};return ESP_OK;}
esp_err_t sdr_spectrum_stop(void *owner,uint32_t id){assert(owner==&s_sdr_token&&id==9);assert(quartermaster_radio_owner(true)!=QUARTERMASTER_OWNER_NONE);stops++;return stops==1?ESP_ERR_TIMEOUT:ESP_OK;}
esp_err_t sdr_spectrum_diagnostics(void *owner,uint32_t id,char *out,uint32_t capacity){(void)owner;(void)id;snprintf(out,capacity,"USB disconnected");return ESP_OK;}
void vTaskDelay(uint32_t ms){
 now_ms+=console_owner_test?31000:ms;delays++;assert(delays<15);
 if(delays>=2){
  quartermaster_radio_cancel(QUARTERMASTER_OWNER_NATIVE);quartermaster_radio_cancel(QUARTERMASTER_OWNER_COMPANION);
  if(console_owner_test){assert(quartermaster_radio_owner(false)==QUARTERMASTER_OWNER_CONSOLE||quartermaster_radio_owner(true)==QUARTERMASTER_OWNER_CONSOLE);quartermaster_radio_cancel(QUARTERMASTER_OWNER_CONSOLE);}
 }
}
int main(void){
 for(int i=0;i<=7;i++){
  reset();failure=i;
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_LORA_START)==ESP_OK);
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_COMPANION,QUARTERMASTER_LORA_STOP)==ESP_ERR_INVALID_STATE);
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_LORA_PROFILE)==ESP_ERR_INVALID_STATE);
  tasks[0](NULL);assert(!leases&&quartermaster_radio_owner(false)==QUARTERMASTER_OWNER_NONE);
  assert(releases==(i!=1&&i!=2));if(i==1)assert(strstr(s_lora.message,"power lease"));if(!i||i==7)assert(events==1&&s_lora.packets==1);if(i==7)assert(deinits==2);
 }
 for(int i=0;i<5;i++){
  reset();failure=i==1?8:i==2?9:i==4?10:0;allocation_fail=i==3;
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_COMPANION,QUARTERMASTER_SDR_START)==ESP_OK);
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_STOP)==ESP_ERR_INVALID_STATE);
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_COMPANION,QUARTERMASTER_SDR_GAIN)==ESP_ERR_INVALID_STATE);
  assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_UP)==ESP_ERR_INVALID_STATE);
  tasks[1](NULL);assert(quartermaster_radio_owner(true)==QUARTERMASTER_OWNER_NONE);
  if(i==0||i==2||i==4)assert(stops==2);else assert(stops==0);
  if(i==2)assert(s_sdr.state==QM_RECEIVER_ERROR&&strstr(s_sdr.message,"disconnected"));
  if(i==4)assert(s_sdr.state==QM_RECEIVER_ERROR&&strstr(s_sdr.message,"status unavailable"));
 }
 reset();task_fail=true;assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_LORA_START)==ESP_ERR_NO_MEM);assert(!s_active[0]);
 task_fail=false;assert(quartermaster_radio_control(QUARTERMASTER_OWNER_COMPANION,QUARTERMASTER_LORA_START)==ESP_OK);
 now_ms=30001;tasks[0](NULL);assert(!s_active[0]&&!hal_creates&&!leases);
 reset();assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_MODE)==ESP_OK);assert(s_sdr.mode==1&&s_sdr.frequency_hz==1090000000);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_TUNE)==ESP_ERR_INVALID_STATE);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_MODE)==ESP_OK);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_TUNE)==ESP_OK&&s_sdr.frequency_hz==144390000);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_UP)==ESP_OK&&s_sdr.frequency_hz==144490000);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_DOWN)==ESP_OK&&s_sdr.frequency_hz==144390000);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_STEP)==ESP_OK&&s_sdr.tune_step_hz==1000000);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE,QUARTERMASTER_SDR_GAIN)==ESP_OK&&s_sdr.manual_gain);
 assert(quartermaster_radio_control(QUARTERMASTER_OWNER_NONE,QUARTERMASTER_SDR_START)==ESP_ERR_INVALID_ARG);
 quartermaster_sdr_context_t context={0};context.view.sample_rate=1024000;uint8_t samples[8192];memset(samples,128,sizeof(samples));
 receive_iq(samples,sizeof(samples),0,&context);assert(s_sdr.blocks>0);
 context.decoder.has_iq_pending=true;receive_iq(samples,sizeof(samples),2,&context);assert(s_sdr.dropped==2&&!context.decoder.has_iq_pending);
 memset(&context,0,sizeof(context));context.view.mode=1;context.view.sample_rate=2000000;
 const uint8_t frame[14]={0x8d,0x40,0x62,0x1d,0x58,0xc3,0x82,0xd6,0x90,0xc8,0xac,0x28,0x63,0xa7};
 uint8_t iq[640];memset(iq,127,sizeof(iq));const unsigned pulses[]={0,2,7,9};
 for(unsigned i=0;i<4;i++)iq[2*(32+pulses[i])]=250;
 for(unsigned bit=0;bit<112;bit++){unsigned high=(frame[bit/8]>>(7-bit%8))&1; iq[2*(32+16+bit*2+(high?0:1))]=250;}
 now_ms=100000;events=0;receive_iq(iq,sizeof(iq),0,&context);assert(context.view.messages==1&&events==1&&s_sdr.aircraft[0].icao==0x40621d);
 assert(s_sdr.aircraft[0].last_seen_ms==now_ms);
 reset();console_owner_test=true;assert(quartermaster_radio_control(QUARTERMASTER_OWNER_CONSOLE,QUARTERMASTER_LORA_START)==ESP_OK);tasks[0](NULL);assert(events==1&&delays>=2&&!leases);
 reset();assert(quartermaster_radio_control(QUARTERMASTER_OWNER_CONSOLE,QUARTERMASTER_SDR_START)==ESP_OK);tasks[1](NULL);assert(stops>=1&&delays>=2&&!leases);console_owner_test=false;
 puts("PASS: stock receiver ownership, PSRAM/task failure, LoRa reservation/start/cleanup retries, packet queue, SDR disconnect/drain, lease expiry, mode/tune and IQ loss reset");
}
