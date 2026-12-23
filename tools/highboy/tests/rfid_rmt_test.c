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
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "rmt_fake.h"
static int step,fail_at,live_alloc,channels,encoders,claims,task=1;
static unsigned enabled;
static bool field,paused,denied,probe_other_task,shutting_down;
static void probe_foreign_owner(void);
static rmt_rx_event_callbacks_t rx;
static rmt_tx_event_callbacks_t tx;
static void *rx_context, *tx_context;
static rmt_simple_encoder_config_t encode;
static rmt_symbol_word_t *dma;
static const rmt_symbol_word_t *transmitted;
static size_t tx_bytes;
static int operation(void){
 if(probe_other_task && task==1)probe_foreign_owner();
 return ++step==fail_at?ESP_FAIL:ESP_OK;
}
const char *esp_err_to_name(int e){(void)e;return "injected";}
static void tracked_free(void *p){if(p)live_alloc--;free(p);}
void *heap_caps_aligned_alloc(size_t a,size_t n,unsigned caps){assert(a==64&&caps==3);if(operation())return NULL;void *p=calloc(1,n);if(p)live_alloc++;return p;}
void *heap_caps_malloc(size_t n,unsigned caps){return heap_caps_aligned_alloc(64,n,caps);}
void *xTaskGetCurrentTaskHandle(void){return (void*)(uintptr_t)task;}
bool rf_frontend_can_access(int mode){assert(mode==1);return !denied;}
static unsigned shutdown_poll;
bool rf_frontend_is_lf_shutting_down(void) {
  if (shutdown_poll && --shutdown_poll == 0) shutting_down = true;
  return shutting_down;
}
int rf_frontend_claim(int mode){assert(mode==1);int r=operation();if(!r)claims++;return r;}
void rf_frontend_release(int mode){assert(mode==1&&claims==1);claims--;}
bool lf_rfid_field_is_on(void){return field;}
bool lf_rfid_field_is_paused(void){return paused;}
static unsigned pullups_selected, low_attempted, low_ready, pull_attempted, pulled_down, output_pins;
int gpio_set_level(int pin, int level) {
  assert((pin == 2 || pin == 11) && !level);
  low_attempted |= 1U << pin;
  int error = operation();
  if (!error) low_ready |= 1U << pin;
  return error;
}
int gpio_reset_pin(int pin){assert(pin==2||pin==11);++pullups_selected;return operation();}
int gpio_set_pull_mode(int pin, int mode) {
  assert((pin == 2 || pin == 11) && mode == 2);
  pull_attempted |= 1U << pin;
  int error = operation();
  if (!error) pulled_down |= 1U << pin;
  return error;
}
int gpio_set_direction(int pin, int mode) {
  assert((pin == 2 || pin == 11) && mode == 1);
  assert(low_ready & (1U << pin));
  int error = operation();
  if (!error) output_pins |= 1U << pin;
  return error;
}
static int new_channel(const rmt_rx_channel_config_t *c,void **out){
 assert(c->resolution_hz==1000000);
 if(channels)assert(channels==1&&!c->flags.with_dma&&c->gpio_num==2&&c->mem_block_symbols==48);
 else assert(c->flags.with_dma&&c->mem_block_symbols==2048);
 int r=operation();
 if(!r){channels++;*out=(void*)(uintptr_t)channels;}
 return r;
}
int rmt_new_rx_channel(const rmt_rx_channel_config_t *c,void **out){assert(c->gpio_num==16);return new_channel(c,out);}
int rmt_new_tx_channel(const rmt_tx_channel_config_t *c,void **out){assert(c->gpio_num==2||c->gpio_num==11);assert(c->trans_queue_depth==1);return new_channel(c,out);}
int rmt_rx_register_event_callbacks(void *c,const rmt_rx_event_callbacks_t *cb,void *arg){assert(c);int r=operation();if(!r){rx=*cb;rx_context=arg;}return r;}
int rmt_tx_register_event_callbacks(void *c,const rmt_tx_event_callbacks_t *cb,void *arg){assert(c);int r=operation();if(!r){tx=*cb;tx_context=arg;}return r;}
int rmt_new_simple_encoder(const rmt_simple_encoder_config_t *e,void **out){int r=operation();if(!r){encoders++;encode=*e;*out=(void*)2;}return r;}
int rmt_apply_carrier(void *c,const rmt_carrier_config_t *cfg){assert(c&&cfg->frequency_hz==125000&&cfg->duty_cycle==0.5f);return operation();}
int rmt_enable(void *c){
 unsigned bit=(unsigned)(uintptr_t)c;
 assert(bit&&!(enabled&bit));int r=operation();if(!r)enabled|=bit;return r;
}
int rmt_disable(void *c){
 unsigned bit=(unsigned)(uintptr_t)c;
 assert(bit&&(enabled&bit));int r=operation();if(!r)enabled&=~bit;return r;
}
int rmt_del_channel(void *c){assert(c&&!enabled);int r=operation();if(!r){channels--;rx.on_recv_done=NULL;tx.on_trans_done=NULL;}return r;}
int rmt_del_encoder(void *e){assert(e&&!enabled);int r=operation();if(!r)encoders--;return r;}
int rmt_receive(void *c,void *buffer,size_t n,const rmt_receive_config_t *cfg){assert(c&&enabled&&cfg->flags.en_partial_rx&&n==2048*4&&cfg->signal_range_max_ns==15000000);dma=buffer;return operation();}
int rmt_transmit(void *c,void *e,const void *data,size_t n,const rmt_transmit_config_t *cfg){assert(c&&e&&enabled&&cfg->flags.queue_nonblocking);transmitted=data;tx_bytes=n;return operation();}
int rmt_tx_wait_all_done(void *c,int timeout){assert(c&&timeout==0);return operation();}
static bool close_during_copy;
static void *copy_block(void *dest, const void *src, size_t size);
#define memcpy copy_block
#define free tracked_free
/* PRODUCTION */
#undef free
#undef memcpy
static void *copy_block(void *dest, const void *src, size_t size) {
  if (close_during_copy) {
    close_during_copy = false;
    assert(lf_rfid_rmt_close() == ESP_ERR_NOT_FINISHED);
    assert(live_alloc == 2 && claims == 1 && enabled && channels == 1);
    probe_foreign_owner();
  }
  return memcpy(dest, src, size);
}
static void probe_foreign_owner(void){
 int original=task,before=step;task=2;
 lf_rfid_rmt_pulse_t pulses[2]={{.duration_us=1},{.duration_us=1}};
 size_t count=99;bool done=true, complete=true;
 assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE)==ESP_ERR_INVALID_STATE);
 assert(lf_rfid_rmt_receive_start()==ESP_ERR_INVALID_STATE);
 assert(lf_rfid_rmt_receive_read(pulses,2,&count,&complete)==ESP_ERR_INVALID_STATE&&count==0&&!complete);
 assert(lf_rfid_rmt_transmit(pulses,2)==ESP_ERR_INVALID_STATE);
 assert(lf_rfid_rmt_transmit_status(&done)==ESP_ERR_INVALID_STATE&&!done);
 assert(lf_rfid_rmt_close()==ESP_ERR_INVALID_STATE);
 assert(step==before);task=original;
}
static void clean(void){fail_at=0;assert(lf_rfid_rmt_close()==ESP_OK);assert(!channels&&!encoders&&!live_alloc&&!claims&&!enabled);}
static void receive(unsigned count,bool last){for(unsigned i=0;i<count;i++)dma[i]=(rmt_symbol_word_t){.duration0=i+1,.duration1=i+2,.level0=1,.level1=0};rmt_rx_done_event_data_t event={.received_symbols=dma,.num_symbols=count,.flags.is_last=last};assert(!rx.on_recv_done((void*)1,&event,rx_context));}
static void stale_callbacks(void) {
  assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE) == ESP_OK);
  assert(lf_rfid_rmt_receive_start() == ESP_OK);
  rmt_rx_event_callbacks_t old_rx = rx;
  void *old_context = rx_context;
  clean();
  assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE) == ESP_OK);
  assert(lf_rfid_rmt_receive_start() == ESP_OK);
  // Deliberately reuse both handle and buffer address for a retired event.
  rmt_rx_done_event_data_t event = {.received_symbols=dma, .num_symbols=1, .flags.is_last=true};
  assert(!old_rx.on_recv_done((void *)1, &event, old_context));
  assert(!rx.on_recv_done((void *)2, &event, rx_context));
  lf_rfid_rmt_pulse_t pulse;
  size_t count;
  bool complete;
  assert(lf_rfid_rmt_receive_read(&pulse, 1, &count, &complete) == ESP_ERR_NOT_FINISHED && !count);
  receive(1, true);
  receive(1, false);
  assert(lf_rfid_rmt_receive_read(&pulse, 1, &count, &complete) == ESP_OK && count == 1 && !complete);
  assert(lf_rfid_rmt_receive_read(&pulse, 1, &count, &complete) == ESP_OK && count == 1 && complete);
  assert(lf_rfid_rmt_receive_start() == ESP_OK);
  receive(0, true);
  assert(lf_rfid_rmt_receive_read(&pulse, 1, &count, &complete) == ESP_OK && !count && complete);
  assert(lf_rfid_rmt_receive_start() == ESP_OK);
  close_during_copy = true;
  receive(1, false);
  assert(!close_during_copy);
  assert(lf_rfid_rmt_receive_read(&pulse, 1, &count, &complete) == ESP_ERR_INVALID_STATE);
  clean();
  assert(!old_rx.on_recv_done((void *)1, &event, old_context));

  assert(lf_rfid_rmt_open(LF_RFID_RMT_PROGRAM) == ESP_OK);
  rmt_tx_event_callbacks_t old_tx = tx;
  old_context = tx_context;
  clean();
  assert(lf_rfid_rmt_open(LF_RFID_RMT_PROGRAM) == ESP_OK);
  assert(lf_rfid_rmt_transmit(&pulse, 1) == ESP_OK);
  assert(!old_tx.on_trans_done((void *)1, NULL, old_context));
  assert(!tx.on_trans_done((void *)2, NULL, tx_context));
  bool done;
  assert(lf_rfid_rmt_transmit_status(&done) == ESP_OK && !done);
  assert(!tx.on_trans_done((void *)1, NULL, tx_context));
  assert(lf_rfid_rmt_transmit_status(&done) == ESP_OK && done);
  assert(lf_rfid_rmt_transmit(&pulse, 1) == ESP_ERR_INVALID_STATE);
  clean();
  assert(lf_rfid_rmt_open(LF_RFID_RMT_PROGRAM) == ESP_OK);
  fail_at = step + 1;
  assert(lf_rfid_rmt_transmit(&pulse, 1) == ESP_FAIL);
  assert(lf_rfid_rmt_transmit(&pulse, 1) == ESP_ERR_INVALID_STATE);
  assert(step == fail_at);
  clean();
  assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE) == ESP_OK);
  fail_at = step + 1;
  assert(lf_rfid_rmt_receive_start() == ESP_FAIL);
  assert(lf_rfid_rmt_receive_start() == ESP_ERR_INVALID_STATE);
  clean();
}
static void query_test(void){
 lf_rfid_rmt_pulse_t p[LF_RFID_RMT_QUERY_PULSES+1]={0};
 p[0]=(lf_rfid_rmt_pulse_t){.level=true,.duration_us=100};
 p[1]=(lf_rfid_rmt_pulse_t){.duration_us=200};
 size_t count=0;
 bool complete=false,done=false;
 rmt_rx_event_callbacks_t prior_rx={0};
 rmt_tx_event_callbacks_t prior_tx={0};
 void *prior_context=NULL;
 for(unsigned order=0;order<2;order++){
  assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY)==ESP_OK);
  assert(channels==2&&claims==1&&enabled==3&&encoders==1&&live_alloc==3);
  assert(lf_rfid_rmt_transmit(p,2)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_rmt_receive_start()==ESP_OK);
  assert(lf_rfid_rmt_transmit(p,LF_RFID_RMT_QUERY_PULSES+1)==ESP_ERR_INVALID_ARG);
  lf_rfid_rmt_pulse_t huge={.duration_us=UINT32_MAX};
  assert(lf_rfid_rmt_transmit(&huge,1)==ESP_ERR_INVALID_SIZE);
  assert(lf_rfid_rmt_transmit(p,2)==ESP_OK);
  assert(lf_rfid_rmt_transmit(p,2)==ESP_ERR_INVALID_STATE&&transmitted!=dma&&tx_bytes==4);
  assert(rx_context==tx_context);
  assert(!tx.on_trans_done((void*)1,NULL,tx_context));
  assert(!rx.on_recv_done((void*)2,NULL,rx_context));
  if(prior_context){
   assert(!prior_rx.on_recv_done((void*)1,NULL,prior_context));
   assert(!prior_tx.on_trans_done((void*)2,NULL,prior_context));
  }
  assert(lf_rfid_rmt_transmit_status(&done)==ESP_OK&&!done);
  assert(lf_rfid_rmt_receive_read(p,2,&count,&complete)==ESP_ERR_NOT_FINISHED);
  if(order)receive(1,true);
  assert(!tx.on_trans_done((void*)2,NULL,tx_context));
  assert(lf_rfid_rmt_transmit_status(&done)==ESP_OK&&done);
  if(!order)receive(1,true);
  assert(lf_rfid_rmt_receive_read(p,2,&count,&complete)==ESP_OK&&complete&&count==2);
  assert(lf_rfid_rmt_receive_start()==ESP_OK);
  assert(lf_rfid_rmt_transmit(p,2)==ESP_OK);
  assert(!tx.on_trans_done((void*)2,NULL,tx_context));
  assert(lf_rfid_rmt_transmit_status(&done)==ESP_OK&&done);
  prior_rx=rx;prior_tx=tx;prior_context=tx_context;
  clean();
 }
 assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY)==ESP_OK);
 assert(lf_rfid_rmt_receive_start()==ESP_OK);
 receive(1,false);
 assert(lf_rfid_rmt_receive_read(p,2,&count,&complete)==ESP_ERR_INVALID_STATE&&!count);
 assert(lf_rfid_rmt_transmit(p,2)==ESP_ERR_INVALID_STATE);
 clean();
 assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY)==ESP_OK);
 assert(lf_rfid_rmt_receive_start()==ESP_OK);
 receive(0,true);
 assert(lf_rfid_rmt_transmit(p,2)==ESP_ERR_INVALID_STATE);
 clean();
 assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY)==ESP_OK);
 assert(lf_rfid_rmt_receive_start()==ESP_OK);
 fail_at=step+1;
 assert(lf_rfid_rmt_transmit(p,2)==ESP_FAIL);
 assert(lf_rfid_rmt_receive_read(p,2,&count,&complete)==ESP_ERR_INVALID_STATE);
 clean();
 for(int failure=1;failure<=11;failure++){
  assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY)==ESP_OK);
  assert(lf_rfid_rmt_receive_start()==ESP_OK);
  assert(lf_rfid_rmt_transmit(p,2)==ESP_OK);
  fail_at=step+failure;
  assert(lf_rfid_rmt_close()==ESP_FAIL&&claims==1&&live_alloc==3);
  assert(lf_rfid_rmt_receive_read(p,2,&count,&complete)==ESP_ERR_INVALID_STATE);
  assert(lf_rfid_rmt_transmit_status(&done)==ESP_ERR_INVALID_STATE);
  clean();
 }
}
static void idle_routes(void) {
  const unsigned both = (1U << 2) | (1U << 11);
  for (int fault = 0; fault <= 6; ++fault) {
    assert(!lf_rfid_rmt_open(LF_RFID_RMT_QUERY));
    low_attempted = low_ready = pull_attempted = pulled_down = output_pins = 0;
    // Both channels disable, both delete, then the encoder deletes.
    if (fault) fail_at = step + 5 + fault;
    assert(lf_rfid_rmt_close() == (fault ? ESP_FAIL : ESP_OK));
    assert(low_attempted == both && pull_attempted == both && !pullups_selected);
    if (fault) {
      assert(claims == 1 && live_alloc == 3 && !channels && !enabled);
      if (fault == 1 || fault == 4) assert(output_pins == low_ready && low_ready != both);
      if (fault == 2 || fault == 5) assert(output_pins == both && pulled_down != both);
      if (fault == 3 || fault == 6) assert(output_pins != both && low_ready == both);
      clean();
    }
    assert(!claims && !live_alloc && !pullups_selected);
    assert(output_pins == both && pulled_down == both && low_ready == both);
  }
}
static void shutdown_pending(void) {
  assert(lf_rfid_rmt_open(LF_RFID_RMT_QUERY) == ESP_OK);
  assert(lf_rfid_rmt_receive_start() == ESP_OK);
  lf_rfid_rmt_pulse_t ignored_pair[2] = {{.duration_us = 1}, {.duration_us = 1}};
  int calls = step;
  shutdown_poll = 2;
  assert(lf_rfid_rmt_transmit(ignored_pair, 2) == ESP_ERR_INVALID_STATE);
  assert(shutting_down && !shutdown_poll && !s_has_tx_attempt && !s_accept_tx && step == calls);
  clean();
  assert(!pullups_selected);
  shutting_down = false;
  for (int mode = 0; mode < LF_RFID_RMT_MODE_COUNT; ++mode) {
    assert(lf_rfid_rmt_open(mode) == ESP_OK);
    if (mode == LF_RFID_RMT_QUERY) assert(lf_rfid_rmt_receive_start() == ESP_OK);
    int before = step;
    shutting_down = true;
    lf_rfid_rmt_pulse_t ignored = {.duration_us = 1};
    assert(lf_rfid_rmt_receive_start() == ESP_ERR_INVALID_STATE);
    assert(lf_rfid_rmt_transmit(&ignored, 1) == ESP_ERR_INVALID_STATE);
    assert(before == step && !s_has_tx_attempt && !s_tx_submitted && claims == 1);
    fail_at = step + 1;
    assert(lf_rfid_rmt_close() == ESP_FAIL && claims == 1);
    clean();
    shutting_down = false;
  }
}
int main(void){
 idle_routes();
 shutdown_pending();
 query_test();
 assert(lf_rfid_rmt_open(-1)==ESP_ERR_INVALID_ARG);denied=true;assert(lf_rfid_rmt_open(0)==ESP_ERR_INVALID_STATE);denied=false;
 field=true;assert(lf_rfid_rmt_open(LF_RFID_RMT_PROGRAM)==ESP_ERR_INVALID_STATE);field=false;
 paused=true;
 for(int mode=0;mode<LF_RFID_RMT_MODE_COUNT;mode++){
  assert(lf_rfid_rmt_open(mode)==ESP_ERR_INVALID_STATE&&!claims&&!live_alloc);
 }
 paused=false;
 assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE)==ESP_OK);
 paused=true;assert(lf_rfid_rmt_close()==ESP_OK&&claims==1&&!live_alloc);
 paused=false;rf_frontend_release(1);
 probe_other_task=true;
 stale_callbacks();
 for(int mode=0;mode<LF_RFID_RMT_MODE_COUNT;mode++){
  step=fail_at=0;assert(lf_rfid_rmt_open(mode)==ESP_OK);int steps=step;clean();
  for(int f=1;f<=steps;f++){step=0;fail_at=f;assert(lf_rfid_rmt_open(mode)!=ESP_OK);clean();}
 }
 assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE)==ESP_OK);task=2;assert(lf_rfid_rmt_close()==ESP_ERR_INVALID_STATE);task=1;
 assert(lf_rfid_rmt_receive_start()==ESP_OK);size_t count;bool complete;lf_rfid_rmt_pulse_t out[7];
 assert(lf_rfid_rmt_receive_read(out,7,&count,&complete)==ESP_ERR_NOT_FINISHED);
 for(unsigned batch=0;batch<24;batch++){
  receive(9,batch==23);unsigned got=0;
  while(got<18){assert(lf_rfid_rmt_receive_read(out,7,&count,&complete)==ESP_OK);for(size_t i=0;i<count;i++,got++){assert(out[i].level==(got%2==0));assert(out[i].duration_us==got/2+1+got%2);}}
 }
 assert(complete);assert(lf_rfid_rmt_receive_start()==ESP_OK);
 for(unsigned i=0;i<9;i++)receive(1,false);
 assert(lf_rfid_rmt_receive_read(out,7,&count,&complete)==ESP_ERR_INVALID_RESPONSE);clean();
 assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE)==ESP_OK);assert(lf_rfid_rmt_receive_start()==ESP_OK);
 rmt_rx_done_event_data_t bad={.received_symbols=dma+2047,.num_symbols=2};rx.on_recv_done((void*)1,&bad,rx_context);
 assert(lf_rfid_rmt_receive_read(out,7,&count,&complete)==ESP_ERR_INVALID_RESPONSE);clean();
 assert(lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE)==ESP_OK);assert(lf_rfid_rmt_receive_start()==ESP_OK);
 bad.received_symbols=(rmt_symbol_word_t*)((uint8_t*)dma+1);bad.num_symbols=1;
 rx.on_recv_done((void*)1,&bad,rx_context);assert(lf_rfid_rmt_receive_read(out,7,&count,&complete)==ESP_ERR_INVALID_RESPONSE);clean();
 for(int mode=LF_RFID_RMT_EMULATE;mode<=LF_RFID_RMT_PROGRAM;mode++){
  assert(lf_rfid_rmt_open(mode)==ESP_OK);
  lf_rfid_rmt_pulse_t pulses[]={{.level=true,.duration_us=70000},{.level=false,.duration_us=15}};
  assert(lf_rfid_rmt_transmit(pulses,2)==ESP_OK);assert(tx_bytes==8);
  rmt_symbol_word_t encoded[19];bool done=false;size_t produced=encode.callback(transmitted,tx_bytes,0,19,encoded,&done,NULL);
  assert(produced==(mode==LF_RFID_RMT_EMULATE?19:2));assert(done==(mode==LF_RFID_RMT_PROGRAM));
  bool finished=true;assert(lf_rfid_rmt_transmit_status(&finished)==ESP_OK&&!finished);
  int allocated=live_alloc;fail_at=step+1;assert(lf_rfid_rmt_close()==ESP_FAIL);assert(enabled&&live_alloc==allocated&&claims);probe_foreign_owner();
  tx.on_trans_done((void*)1,NULL,tx_context);fail_at=0;assert(lf_rfid_rmt_transmit_status(&finished)==ESP_ERR_INVALID_STATE&&!finished);clean();
  for(int failure=1;failure<=9;failure++){
   assert(lf_rfid_rmt_open(mode)==ESP_OK);fail_at=step+failure;int result=lf_rfid_rmt_close();
   if(result!=ESP_OK)assert(claims&&live_alloc);clean();
  }
 }
 puts("PASS: production LF RMT shutdown refusal, partial DMA/FIFO, overflow, owner isolation, one-shot/repeated encoding and every startup/teardown failure");
}
