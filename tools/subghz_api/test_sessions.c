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

static void wait_phase(tos_api_subghz_phase_t phase) {
  for(unsigned i=0;i<1000;++i) {
    portENTER_CRITICAL(&s_session_lock);bool ready=s_session.phase==phase;
    portEXIT_CRITICAL(&s_session_lock);
    if(ready)return;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(!"session phase timed out");
}
static int poll_session(tos_subghz_signal_t *out) {
  bool owned=false;int count=tos_api_subghz_session_poll(out,&owned);assert(owned);return count;
}
#include "test_diag.c"

static void test_stream_delivery(void) {
  enum { RESULTS = 160 };
  uint32_t session=0;
  s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_rx_start(433920000,3,&session)==ESP_OK);
  assert(host_local_rf_lock(100));
  s_delivery_events=0;s_delivery_waits=0;s_delivery_release=false;
  s_delivery_test=true;s_fault=NORMAL;
  host_local_rf_unlock();
  for(unsigned index=0;index<RESULTS;++index) {
    for(unsigned wait=0;wait<1000&&s_delivery_waits<=index;++wait) {
      struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(s_delivery_waits==index+1);
    // Freeze the worker at its idle wait: the app must still own the RF lifetime gate.
    assert(host_local_rf_lock(0));host_local_rf_unlock();
    tos_subghz_signal_t signal={0};int received=0;
    for(unsigned wait=0;wait<1000&&!received;++wait) {
      received=poll_session(&signal);assert(received>=0);
      if(!received){struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);}
    }
    assert(received==1&&signal.decoded&&signal.value==index);
    int32_t raw[6];assert(tos_api_subghz_get_raw(raw,6)==6&&raw[0]==350+(int32_t)index);
    assert(poll_session(&signal)==0&&tos_subghz_stream_error()==ESP_OK);
    if(index+1<RESULTS)s_delivery_release=true;
  }
  assert(s_delivery_events==RESULTS);
  s_fault=RX_TIMEOUT;s_delivery_test=false;s_delivery_release=true;
  assert(tos_api_subghz_session_stop(session)==ESP_OK);clean();s_fault=NORMAL;
  puts("PASS: stream idle wait releases RF lock; 160 ordered paired results drain without queue growth");
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  uint32_t id=99;tos_subghz_signal_t signal={0};bool owned=true;
  assert(tos_api_subghz_session_poll(&signal,&owned)==0 && !owned);
  assert(tos_api_subghz_rx_start(350000000,6,&id)==ESP_ERR_INVALID_ARG && id==0);
  assert(tos_api_subghz_rx_start(433920000,0,&id)==ESP_ERR_INVALID_ARG && id==0);
  assert(tos_api_subghz_rx_start(433920000,6,NULL)==ESP_ERR_INVALID_ARG);
  assert(tos_api_subghz_spectrum_start(300000000,1000000,&id)==ESP_ERR_INVALID_ARG);
  s_allowed=false;assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_ERR_NOT_SUPPORTED);
  s_allowed=true;s_fail_task=true;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_ERR_NO_MEM && id==0);clean();
  s_fail_task=false;s_resource_busy=true;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_ERR_INVALID_STATE && id==0);
  wait_phase(TOS_SUBGHZ_SESSION_IDLE);clean();s_resource_busy=false;
  s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_OK && id!=0);
  assert(poll_session(&signal)==0);
  unsigned creates=s_rx_creates, arms=s_rx_arms, recovers=s_recovers;
  for(unsigned i=0;i<20;++i)vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  assert(s_rx_creates==creates && s_rx_arms==arms && s_recovers==recovers);
  assert(host_local_rf_lock(100));
  assert(s_channel_live && s_channel_enabled && s_resource_live && s_power==1 && s_is_rx_pending);
  s_task=2;assert(!cc1101_lease_enter());s_task=1;
  assert(poll_session(&signal)==0);
  host_local_rf_unlock();
  uint32_t other=0;assert(tos_api_subghz_rx_start(433920000,6,&other)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_receive(&signal,433920000,6,100)==ESP_ERR_INVALID_STATE);
  int32_t timings[]={350,-700,350};
  assert(tos_api_subghz_tx_raw(timings,3,433920000)==ESP_ERR_INVALID_STATE);
  s_fault=NORMAL;
  for(unsigned i=0;i<1000;++i) {
    if(poll_session(&signal)==1)break;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(signal.freq_hz==433920000 && signal.value==42);
  int32_t raw[6];assert(tos_api_subghz_get_raw(raw,6)==6 && raw[0]==350 && raw[1]==-700);
  assert(tos_api_subghz_set_frequency(433920000)==ESP_OK);
  for(unsigned i=0;i<1000;++i){if(poll_session(&signal)==1)break;vTaskDelay(SUBGHZ_SESSION_RETRY_MS);}
  assert(signal.freq_hz==433920000&&signal.value==42&&tos_subghz_stream_error()==ESP_OK);
  assert(s_session.phase==TOS_SUBGHZ_SESSION_RUNNING);
  s_pause_session=true;
  assert(tos_api_subghz_set_frequency(315000000)==ESP_OK);
  assert(tos_api_subghz_set_frequency(433920000)==ESP_OK&&!s_is_session_rx);
  s_pause_session=false;
  for(unsigned i=0;i<1000;++i){if(poll_session(&signal)==1)break;vTaskDelay(SUBGHZ_SESSION_RETRY_MS);}
  assert(signal.freq_hz==433920000&&signal.value==42&&tos_subghz_stream_error()==ESP_OK);
  s_task=4;
  assert(tos_api_subghz_session_stop(id)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_set_frequency(315000000)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_session_poll(&signal,&owned)==0 && !owned);s_task=1;
  assert(tos_api_subghz_set_frequency(315000000)==ESP_OK);
  for(unsigned i=0;i<1000;++i) {
    if(poll_session(&signal)==1 && signal.freq_hz==315000000)break;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(signal.freq_hz==315000000);
  for(unsigned i=0;i<1000;++i) {
    portENTER_CRITICAL(&s_session_lock);bool pending=s_session.has_new || tos_subghz_stream_ready();
    portEXIT_CRITICAL(&s_session_lock);
    if(pending)break;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  // Finish any producer already inside the RF gate before draining its bounded FIFO.
  s_pause_session=true;
  assert(host_local_rf_lock(100));
  s_fault=RX_TIMEOUT;
  host_local_rf_unlock();
  enum { DRAIN_MAX_RESULTS = 64, DRAIN_MAX_POLLS = 1000 };
  unsigned snapshots=0;
  bool drained=false;
  for(unsigned i=0;i<DRAIN_MAX_POLLS;++i) {
    int snapshot=poll_session(&signal);
    assert(snapshot>=0);
    if(snapshot==1) {
      assert(signal.value==42 && signal.freq_hz==315000000);
      assert(++snapshots<=DRAIN_MAX_RESULTS);
    } else if(!tos_subghz_stream_pending()) {
      drained=true;
      break;
    }
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(drained && snapshots>0 && tos_subghz_stream_error()==ESP_OK);
  assert(poll_session(&signal)==0);
  s_pause_session=false;
  s_allowed=false;
  assert(poll_session(&signal)==-ESP_ERR_NOT_SUPPORTED);
  assert(tos_api_subghz_session_stop(id)==ESP_ERR_NOT_SUPPORTED);
  s_allowed=true;
  s_stopped=true;assert(tos_api_subghz_session_stop(id)==ESP_OK);s_stopped=false;clean();
  assert(tos_api_subghz_session_stop(id)==ESP_OK);
  assert(tos_api_subghz_session_stop(0)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_session_stop(id-1)==ESP_ERR_INVALID_STATE);
  // Hardware timeouts must not be mistaken for an ordinary empty RX window.
  s_fault=FAIL_PRESET;
  assert(tos_api_subghz_rx_start(433920000,6,&other)==ESP_ERR_TIMEOUT && other==0);
  wait_phase(TOS_SUBGHZ_SESSION_IDLE);clean();s_fault=NORMAL;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_OK);
  s_fault=FAIL_DISABLE;
  assert(tos_api_subghz_session_stop(id)==ESP_ERR_TIMEOUT);
  wait_phase(TOS_SUBGHZ_SESSION_STOPPING);
  assert(!cc1101_lease_enter());
  s_fault=NORMAL;wait_phase(TOS_SUBGHZ_SESSION_IDLE);
  assert(tos_api_subghz_session_stop(id)==ESP_OK);clean();
  s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_OK);
  assert(host_local_rf_lock(100));
  s_fail_allocation=1;s_allocations=0;s_fault=FAIL_ALLOC;
  host_local_rf_unlock();
  wait_phase(TOS_SUBGHZ_SESSION_IDLE);
  assert(s_lost_events!=0);
  s_fault=NORMAL;assert(tos_api_subghz_session_stop(id)==ESP_OK);clean();
  s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_OK);
  s_fault=FAIL_RECEIVE;
  wait_phase(TOS_SUBGHZ_SESSION_IDLE);
  s_fault=NORMAL;assert(tos_api_subghz_session_stop(id)==ESP_OK);clean();
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_OK);
  tos_api_subghz_cancel_owner((void *)4);assert(poll_session(&signal)>=0);
  tos_api_subghz_cancel_owner((void *)1);wait_phase(TOS_SUBGHZ_SESSION_IDLE);clean();
  assert(tos_api_subghz_session_poll(&signal,&owned)==0 && !owned);
  s_task=4;assert(tos_api_subghz_rx_start(433920000,6,&other)==ESP_OK);
  s_task=1;assert(tos_api_subghz_session_stop(other)==ESP_ERR_INVALID_STATE);
  s_task=4;assert(tos_api_subghz_session_stop(other)==ESP_OK);s_task=1;clean();
  s_pause_session=true;
  assert(tos_api_subghz_rx_start(433920000,6,&id)==ESP_ERR_TIMEOUT && id==0);
  tos_api_subghz_cancel_owner((void *)1);s_pause_session=false;
  wait_phase(TOS_SUBGHZ_SESSION_IDLE);clean();
  assert(tos_api_subghz_spectrum_start(433920000,1000000,&id)==ESP_OK);
  assert(tos_api_subghz_session_stop(other)==ESP_ERR_INVALID_STATE);
  assert(poll_session(&signal)==-ESP_ERR_INVALID_STATE);
  float bins[80];uint32_t start=123,step=456;
  for(unsigned i=0;i<80;++i)bins[i]=99;
  assert(host_local_rf_lock(100));
  assert(tos_api_subghz_spectrum_poll(&start,&step,bins,80)==0);
  assert(start==123 && step==456 && bins[0]==99);
  host_local_rf_unlock();
  assert(tos_api_subghz_spectrum_poll(&start,&step,bins,79)==-ESP_ERR_INVALID_SIZE);
  assert(start==123 && step==456 && bins[0]==99);
  int count=0;
  for(unsigned i=0;i<1000;++i) {
    count=tos_api_subghz_spectrum_poll(&start,&step,bins,80);
    if(count==80)break;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(count==80 && start==433420000 && step==12500 && bins[79]==-68.0f);
  assert(tos_api_subghz_set_frequency(315000000)==ESP_ERR_INVALID_STATE);
  s_fault=FAIL_TUNE;wait_phase(TOS_SUBGHZ_SESSION_IDLE);
  start=123;step=456;bins[0]=99;
  assert(tos_api_subghz_spectrum_poll(&start,&step,bins,80)<0);
  assert(start==123 && step==456 && bins[0]==99);
  s_fault=NORMAL;assert(tos_api_subghz_session_stop(id)==ESP_OK);clean();
  test_stream_delivery();
  test_diagnostic_sessions();
  s_session_sequence=UINT32_MAX;
  assert(tos_api_subghz_rx_start(433920000,6,&other)==ESP_ERR_INVALID_STATE && other==0);
  assert(s_clear_events>=4);
  assert(pthread_cancel(s_thread)==0);assert(pthread_join(s_thread,NULL)==0);
  if(s_decode_created){assert(pthread_cancel(s_decode_thread)==0);assert(pthread_join(s_decode_thread,NULL)==0);}
  free(s_last_raw);s_last_raw=NULL;s_last_raw_count=0;
  puts("PASS: persistent Sub-GHz RX across empty waits, nonblocking snapshot polls, retune, allocation/rearm failures, cancellation, ownership and retained cleanup");
}
