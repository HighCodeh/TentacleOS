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

#include "test_platform.h"
#include <stdatomic.h>
#include <time.h>
void *stream_test_memcpy(void *,const void *,size_t);
#undef memcpy
#define memcpy stream_test_memcpy
#include "subghz_capture.c"
#define TAG STREAM_TAG
#include "tos_subghz_stream.c"
#undef TAG
#undef memcpy
static void *poll_overflow_destination;
void *stream_test_memcpy(void *out,const void *in,size_t size) {
  if(out==poll_overflow_destination){
    poll_overflow_destination=NULL;rmt_symbol_word_t symbol={.duration0=100};
    rmt_rx_done_event_data_t event={.received_symbols=&symbol,.num_symbols=1};
    for(unsigned i=0;i<16;++i)assert(tos_subghz_stream_push_isr(&event,1)==ESP_OK);
    assert(tos_subghz_stream_push_isr(&event,1)==ESP_ERR_NO_MEM);
  }
  return memcpy(out,in,size);
}

static pthread_t worker;
static pthread_mutex_t notify_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t notify_condition = PTHREAD_COND_INITIALIZER;
static unsigned notifications;
static void (*worker_entry)(void *);
static atomic_bool hold_decode, decode_entered;
static atomic_uint decode_calls;
static FILE *replay_output;
static size_t allocations;
static unsigned fail_allocation;
void *heap_caps_malloc(size_t size, unsigned caps) {
  assert(caps&(MALLOC_CAP_INTERNAL|MALLOC_CAP_SPIRAM));
  if(fail_allocation && ++allocations==fail_allocation)return NULL;
  return malloc(size);
}
void *heap_caps_calloc(size_t count,size_t size,unsigned caps) {
  void *p=heap_caps_malloc(count*size,caps);if(p)memset(p,0,count*size);return p;
}
int64_t esp_timer_get_time(void) { struct timespec now;assert(!clock_gettime(CLOCK_MONOTONIC,&now));return (int64_t)now.tv_sec*1000000+now.tv_nsec/1000; }
void vTaskDelay(TickType_t ticks) {
  assert(ticks==1);struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
}
static void *run_worker(void *arg){worker_entry(arg);return NULL;}
BaseType_t xTaskCreatePinnedToCore(void(*task)(void*),const char*name,uint32_t stack,void*arg,
                                 int priority,TaskHandle_t*out,int core) {
  assert(!strcmp(name,"subghz_decode")&&stack==8192&&arg==NULL&&priority==SYS_PRIO_SERVICE_LO&&core==SYS_CORE_RADIO);
  worker_entry=task;assert(!pthread_create(&worker,NULL,run_worker,NULL));*out=(void*)1;return pdPASS;
}
static void unlock_notify(void *lock){assert(!pthread_mutex_unlock(lock));}
uint32_t ulTaskNotifyTake(BaseType_t clear,TickType_t timeout) {
  assert(clear&&timeout==portMAX_DELAY);assert(!pthread_mutex_lock(&notify_lock));
  unsigned n=0;pthread_cleanup_push(unlock_notify,&notify_lock);
  while(!notifications)assert(!pthread_cond_wait(&notify_condition,&notify_lock));
  n=notifications;notifications=0;pthread_cleanup_pop(1);return n;
}
void xTaskNotifyGive(TaskHandle_t task) {
  assert(task==(void*)1);assert(!pthread_mutex_lock(&notify_lock));++notifications;
  assert(!pthread_cond_signal(&notify_condition));assert(!pthread_mutex_unlock(&notify_lock));
}
static int32_t pulse(unsigned index){return index%2?-(int32_t)(100+index):(int32_t)(100+index);}
bool subghz_protocol_registry_decode_all(const int32_t *pulses,size_t count,subghz_data_t *out) {
  if(replay_output){
    uint32_t size=(uint32_t)count;assert(count<=1024);
    assert(fwrite(&size,sizeof(size),1,replay_output)==1);
    assert(fwrite(pulses,sizeof(*pulses),count,replay_output)==count);return false;
  }
  ++decode_calls;decode_entered=true;
  while(hold_decode)vTaskDelay(1);
  assert(count>0&&count<=1024);
  unsigned first=(unsigned)(pulses[0]>0?pulses[0]:-pulses[0])-100;
  for(size_t i=0;i<count;++i)assert(pulses[i]==pulse(first+i));
  *out=(subghz_data_t){.protocol_name="Princeton",.raw_value=first,.bit_count=24};return true;
}
static void feed(unsigned first,unsigned count,uint32_t arm,bool last) {
  rmt_symbol_word_t data[512];assert(count<=1024&&count%2==0);
  for(unsigned i=0;i<count/2;++i)data[i]=(rmt_symbol_word_t){.duration0=100+first+2*i,.level0=1,.duration1=101+first+2*i,.level1=0};
  rmt_rx_done_event_data_t event={.received_symbols=data,.num_symbols=count/2,.flags.is_last=last};
  assert(tos_subghz_stream_push_isr(&event,arm)==ESP_OK);
  memset(data,0,sizeof(data)); // DMA reuse must not corrupt either ring or submitted decode input.
  assert(tos_subghz_stream_drain()==ESP_OK);
}
static void wait_decode(void){for(unsigned n=0;n<2000&&!decode_entered;++n)vTaskDelay(1);assert(decode_entered);}
static void close_stream(void){
  for(unsigned n=0;n<2000;++n){if(tos_subghz_stream_close()==ESP_OK)return;vTaskDelay(1);}assert(!"decoder did not quiesce");
}
static void poll_result(unsigned first,size_t count,uint32_t frequency) {
  for(unsigned n=0;n<2000&&!tos_subghz_stream_ready();++n)vTaskDelay(1);
  tos_subghz_signal_t signal;int32_t raw[1024];size_t n=0;
  assert(tos_subghz_stream_poll(&signal,raw,&n)==1&&n==count&&signal.value==first&&signal.freq_hz==frequency);
  for(size_t i=0;i<count;++i)assert(raw[i]==pulse(first+i));
}
static void test_ring(void) {
  subghz_capture_t *ring=NULL;assert(subghz_capture_create(4,3,&ring)==ESP_ERR_INVALID_ARG);
  assert(subghz_capture_create(4,2,&ring)==ESP_OK);
  rmt_symbol_word_t raw[4]={{.duration0=42}};
  assert(subghz_capture_push_isr(ring,&(subghz_capture_block_t){.symbols=raw,.count=4,.event_sequence=1,.arm_sequence=1,.is_last=false})==ESP_OK);raw[0].duration0=99;
  assert(subghz_capture_push_isr(ring,&(subghz_capture_block_t){.symbols=raw,.count=4,.event_sequence=2,.arm_sequence=1,.is_last=false})==ESP_OK);
  assert(subghz_capture_push_isr(ring,&(subghz_capture_block_t){.symbols=raw,.count=4,.event_sequence=3,.arm_sequence=1,.is_last=false})==ESP_ERR_NO_MEM);
  subghz_capture_block_t block;assert(subghz_capture_acquire(ring,&block)&&block.symbols[0].duration0==42&&block.event_sequence==1);
  assert(!subghz_capture_acquire(ring,&block));subghz_capture_release(ring);
  assert(subghz_capture_acquire(ring,&block)&&block.symbols[0].duration0==99);subghz_capture_release(ring);
  assert(subghz_capture_error(ring)==ESP_ERR_NO_MEM);subghz_capture_reset_quiescent(ring);
  assert(subghz_capture_push_isr(ring,&(subghz_capture_block_t){.symbols=NULL,.count=1,.event_sequence=1,.arm_sequence=1,.is_last=true})==ESP_ERR_INVALID_SIZE&&subghz_capture_queued(ring)==0);
  subghz_capture_reset_quiescent(ring);atomic_store(&ring->head,UINT32_MAX-1);atomic_store(&ring->tail,UINT32_MAX-1);
  for(unsigned i=0;i<8;++i){assert(subghz_capture_push_isr(ring,&(subghz_capture_block_t){.symbols=raw,.count=4,.event_sequence=i,.arm_sequence=1,.is_last=false})==ESP_OK);assert(subghz_capture_acquire(ring,&block)&&block.event_sequence==i);subghz_capture_release(ring);}
  subghz_capture_destroy(ring);
}
static int replay(const char *input,const char *output) {
  FILE *source=fopen(input,"rb");assert(source);replay_output=fopen(output,"wb");assert(replay_output);
  assert(tos_subghz_stream_start(433920000)==ESP_OK);
  uint32_t fields[3];
  while(fread(fields,sizeof(fields),1,source)==1){
    unsigned count=fields[0];assert(count<=1024);
    int32_t pulses[1024];assert(fread(pulses,sizeof(*pulses),count,source)==count);
    rmt_symbol_word_t data[512]={0};
    for(unsigned i=0;i<count;++i){
      int32_t value=pulses[i];unsigned duration=(unsigned)(value<0?-value:value);assert(duration<=32767);
      if(i%2){data[i/2].duration1=duration;data[i/2].level1=value>0;}
      else{data[i/2].duration0=duration;data[i/2].level0=value>0;}
    }
    rmt_rx_done_event_data_t event={.received_symbols=data,.num_symbols=(count+1)/2,.flags.is_last=fields[2]};
    assert(tos_subghz_stream_push_isr(&event,fields[1])==ESP_OK);memset(data,0,sizeof(data));
    assert(tos_subghz_stream_drain()==ESP_OK);
    while(tos_subghz_stream_ready()){tos_subghz_signal_t signal;int32_t raw[1024];size_t n;assert(tos_subghz_stream_poll(&signal,raw,&n)==1);}
  }
  assert(feof(source));fclose(source);
  for(unsigned i=0;i<5000;++i){
    while(tos_subghz_stream_ready()){tos_subghz_signal_t signal;int32_t raw[1024];size_t n;assert(tos_subghz_stream_poll(&signal,raw,&n)==1);}
    portENTER_CRITICAL(&s_lock);bool done=s_result_tail==s_job_head;portEXIT_CRITICAL(&s_lock);
    if(done)break;
    vTaskDelay(1);
  }
  assert(s_result_tail==s_job_head);close_stream();fclose(replay_output);
  assert(!pthread_cancel(worker));assert(!pthread_join(worker,NULL));return 0;
}
int main(int argc,char **argv) {
  if(argc==3)return replay(argv[1],argv[2]);
  assert(argc==1);
  test_ring();
  for(unsigned fail=1;fail<=5;++fail){allocations=0;fail_allocation=fail;assert(tos_subghz_stream_start(433920000)==ESP_ERR_NO_MEM);assert(!tos_subghz_stream_allocated());}
  fail_allocation=0;hold_decode=true;decode_entered=false;
  assert(tos_subghz_stream_start(433920000)==ESP_OK);
  feed(0,512,1,false);wait_decode();
  for(unsigned i=1;i<5;++i)feed(i*512,512,1,false);
  assert(decode_calls==1&&s_job_head==5&&s_decode_cursor==0&&subghz_capture_queued(s_capture)==0);
  hold_decode=false;poll_result(0,512,433920000);poll_result(0,1024,433920000);
  for(unsigned i=1;i<4;++i)poll_result(i*512,1024,433920000);
  feed(6000,200,2,true);poll_result(6000,200,433920000); // new arm cannot inherit prior RAW.
  feed(7000,100,3,true);poll_result(7000,100,433920000);
  feed(9000,100,4,false);++s_event_sequence; // explicit discontinuity in a still-armed stream
  feed(10000,100,4,true);poll_result(10000,100,433920000);close_stream();
  hold_decode=true;decode_entered=false;assert(tos_subghz_stream_start(315000000)==ESP_OK);
  feed(0,512,1,false);wait_decode();
  assert(tos_subghz_stream_close()==ESP_ERR_TIMEOUT&&tos_subghz_stream_allocated());
  assert(tos_subghz_stream_start(868350000)==ESP_ERR_INVALID_STATE&&!tos_subghz_stream_ready());
  hold_decode=false;close_stream();assert(tos_subghz_stream_start(868350000)==ESP_OK);
  feed(8000,200,1,true);poll_result(8000,200,868350000);close_stream();
  assert(tos_subghz_stream_start(433920000)==ESP_OK);feed(0,512,1,false);
  for(unsigned i=0;i<2000&&!tos_subghz_stream_ready();++i)vTaskDelay(1);
  tos_subghz_signal_t unchanged={.value=0xdead};int32_t copy[1024];size_t copied=99;
  poll_overflow_destination=copy;
  assert(tos_subghz_stream_poll(&unchanged,copy,&copied)==-ESP_ERR_NO_MEM);
  assert(unchanged.value==0xdead&&copied==99&&!tos_subghz_stream_ready());close_stream();
  hold_decode=true;decode_entered=false;assert(tos_subghz_stream_start(433920000)==ESP_OK);
  feed(0,512,1,false);wait_decode();
  rmt_symbol_word_t one={.duration0=100};rmt_rx_done_event_data_t only={.received_symbols=&one,.num_symbols=1};
  for(unsigned i=0;i<16;++i)assert(tos_subghz_stream_push_isr(&only,1)==ESP_OK);
  assert(tos_subghz_stream_push_isr(&only,1)==ESP_ERR_NO_MEM);
  assert(tos_subghz_stream_poll(&unchanged,copy,&copied)==-ESP_ERR_NO_MEM);
  assert(tos_subghz_stream_drain()==ESP_ERR_NO_MEM);hold_decode=false;close_stream();
  hold_decode=true;decode_entered=false;assert(tos_subghz_stream_start(433920000)==ESP_OK);
  feed(0,512,1,false);wait_decode();
  for(unsigned i=1;i<64;++i)feed((i%16)*512,512,i+1,false);
  rmt_symbol_word_t raw[256];for(unsigned i=0;i<256;++i)raw[i]=(rmt_symbol_word_t){.duration0=100,.duration1=200};
  rmt_rx_done_event_data_t event={.received_symbols=raw,.num_symbols=256};
  assert(tos_subghz_stream_push_isr(&event,65)==ESP_OK&&tos_subghz_stream_drain()==ESP_ERR_NO_MEM);
  assert(s_job_head==64);hold_decode=false;close_stream();
  assert(tos_subghz_stream_start(433920000)==ESP_OK);tos_subghz_stream_fail(ESP_FAIL);
  assert(tos_subghz_stream_poll(&unchanged,copy,&copied)==ESP_FAIL);close_stream();
  assert(!pthread_cancel(worker));assert(!pthread_join(worker,NULL));
  puts("PASS: copied ISR ring, malformed/overflow/wrap/allocation errors, slow decoder independent drain, exact rolling1024/stride512 RAW-result pairs, arm/LAST boundaries, cancellation quiescence/restart, explicit job saturation");
}
