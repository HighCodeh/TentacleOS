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

static tos_subghz_diag_status_t wait_diag_idle(uint32_t id) {
  tos_subghz_diag_status_t status;
  for (unsigned i=0;i<2000;++i) {
    assert(tos_api_subghz_diag_status(id,&status)==ESP_OK);
    if(status.phase==TOS_SUBGHZ_DIAG_IDLE)return status;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(!"diagnostic deadline did not finish");return status;
}
static int read_diag(uint32_t id,tos_subghz_diag_record_t *record,int32_t *raw) {
  for(unsigned i=0;i<1000;++i) {
    int count=tos_api_subghz_diag_read(id,record,raw,TOS_SUBGHZ_DIAG_MAX_PULSES);
    if(count!=0 && count!=-ESP_ERR_TIMEOUT)return count;
    vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  }
  assert(!"diagnostic record missing");return -1;
}
static void *diagnostic_force_stop(void *unused) {
  (void)unused;
  s_task=4;
  while(!s_diag_copy_entered)sched_yield();
  assert(!host_local_rf_lock(0));
  s_diag_copy_pause=false;
  assert(host_local_rf_lock(100));
  // The actual manager suspends only after this same barrier, then unbinds.
  host_local_rf_unlock();
  tos_api_subghz_cancel_owner((void *)1);
  return NULL;
}
static void test_diagnostic_sessions(void) {
  tos_subghz_diag_config_t config={.frequency_hz=433920000,.duration_ms=1000,.slots=32,.preset=6};
  tos_subghz_diag_status_t status;
  tos_subghz_diag_record_t record;
  int32_t raw[TOS_SUBGHZ_DIAG_MAX_PULSES];
  uint32_t id=0,other=0;
  config.slots=7;assert(tos_api_subghz_diag_start(&config,&id)==ESP_ERR_INVALID_ARG && id==0);
  config.slots=32;config.mode=2;assert(tos_api_subghz_diag_start(&config,&id)==ESP_ERR_INVALID_ARG);
  config.mode=0;config.rf_path=5;assert(tos_api_subghz_diag_start(&config,&id)==ESP_ERR_INVALID_ARG);
  config.rf_path=3;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK && id!=0);
  assert(tos_api_subghz_set_frequency(315000000)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_rx_start(433920000,6,&other)==ESP_ERR_INVALID_STATE);
  assert(host_local_rf_lock(100));
  assert(tos_api_subghz_diag_status(id,&status)==ESP_OK && status.rf_switch_v1==1 && status.rf_switch_v2==0);
  assert(tos_api_subghz_diag_read(id,&record,raw,1024)==-ESP_ERR_TIMEOUT);
  host_local_rf_unlock();
  assert(tos_api_subghz_session_stop(id)==ESP_OK);status=wait_diag_idle(id);
  assert(tos_api_subghz_diag_read(id,&record,raw,5)==-ESP_ERR_INVALID_SIZE);
  assert(tos_api_subghz_diag_read(id,&record,raw,TOS_SUBGHZ_DIAG_MAX_PULSES)==1);
  assert(record.raw_count==6 && record.filtered_count==6 && record.signal.decoded && record.signal.value==42);
  assert(raw[0]==350 && raw[1]==-700 && record.event_sequence>0 && record.record_sequence==1);
  assert(record.callback_us<=record.worker_begin_us && record.worker_begin_us<=record.rearm_begin_us &&
         record.rearm_begin_us<=record.rearm_end_us && record.rearm_end_us<=record.status_sample_us && record.status_sample_us<=record.decode_begin_us &&
         record.decode_begin_us<=record.decode_end_us);
  s_task=4;assert(tos_api_subghz_diag_status(id,&status)==ESP_ERR_INVALID_STATE);
  assert(tos_api_subghz_diag_read(id,&record,raw,1024)==-ESP_ERR_INVALID_STATE);s_task=1;
  unsigned restored=s_diag_restore_calls;
  assert(tos_api_subghz_session_stop(id)==ESP_OK);status=wait_diag_idle(id);
  assert(status.path_restored && status.restored_rf_switch_v1==0 && status.restored_rf_switch_v2==1 && s_diag_restore_calls==restored);
  assert(tos_api_subghz_diag_close(id)==ESP_OK && !tos_subghz_diag_allocated());clean();
  assert(tos_api_subghz_diag_read(id,&record,raw,1024)==-ESP_ERR_INVALID_STATE);
  puts("PASS: diagnostic immutable RAW/result pairing, nonblocking RF-lock read/force-kill barrier, original timestamps, owner/stale gates, small buffer retention and path restoration");

  config.rf_path=0;config.mode=1;s_diag_short=true;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(read_diag(id,&record,raw)==1);
  assert(record.raw_count==6 && record.filtered_count==5 && record.removed_short_count==1 && raw[0]==10);
  assert(!record.signal.decoded && (record.flags&TOS_SUBGHZ_DIAG_DECODE_SKIPPED) && !(record.flags&TOS_SUBGHZ_DIAG_LAST));
  assert(record.arm_sequence==1);
  assert(read_diag(id,&record,raw)==1 && record.arm_sequence==1);
  assert(tos_api_subghz_session_stop(id)==ESP_OK);status=wait_diag_idle(id);
  assert(status.arms==1 && status.partial_callbacks>=2 && status.terminal_inflight_discarded);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);s_diag_short=false;clean();
  puts("PASS: partial blocks remain in one RMT transaction, unfiltered10us pulse preserved, decoder bypass explicit and pending tail marked");

  config.mode=0;config.duration_ms=100;s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  status=wait_diag_idle(id);
  assert(status.callbacks==0 && status.waits_without_event>0 && status.status_samples>0 && status.stopped_us>=status.deadline_us);
  assert(read_diag(id,&record,raw)==1 && record.kind==TOS_SUBGHZ_DIAG_STATUS && record.raw_count==0 && record.status_sample_us>0);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);s_fault=NORMAL;clean();
  puts("PASS: finite native monotonic deadline with no EOF, timestamped status-only records and retained drain");

  config.mode=1;config.duration_ms=1000;config.slots=8;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);status=wait_diag_idle(id);
  assert(status.ring_drops>0 && status.ring_high_water==8 && status.terminal_error==ESP_ERR_NO_MEM);
  for(unsigned i=0;i<8;i++){assert(tos_api_subghz_diag_read(id,&record,raw,1024)==1);assert(record.record_sequence==i+1 && record.raw_count==6 && raw[0]==350);}
  assert(tos_api_subghz_diag_read(id,&record,raw,1024)==0);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  puts("PASS: bounded FIFO overflow stops explicitly; eight unread records retained exactly without overwrite");

  config.slots=32;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(host_local_rf_lock(100));
  rmt_symbol_word_t samples[1]={{.duration0=12,.level0=1,.duration1=700,.level1=0}};
  rmt_rx_done_event_data_t event={.received_symbols=samples,.num_symbols=1};
  for(unsigned i=0;i<5;i++)rx_done(s_channel,&event,s_queue);
  samples[0].duration0=99;
  host_local_rf_unlock();status=wait_diag_idle(id);
  assert(status.staging_drops==1);
  unsigned retained=0;
  while(tos_api_subghz_diag_read(id,&record,raw,1024)==1)if(record.raw_count==2){assert(raw[0]==12&&raw[1]==-700);++retained;}
  assert(retained==4);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  puts("PASS: ISR staging copies reused DMA before return; four queued tail blocks drain after stop, fifth loss explicit");

  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(host_local_rf_lock(100));s_diag_queue_fail=true;rx_done(s_channel,&event,s_queue);s_diag_queue_fail=false;host_local_rf_unlock();
  status=wait_diag_idle(id);assert(status.callback_queue_drops==1 && status.terminal_error==ESP_ERR_NO_MEM);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  puts("PASS: callback queue failure counted and acquisition stopped without retaining a reusable pointer");

  for(unsigned bad=0;bad<2;bad++) {
    assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
    assert(host_local_rf_lock(100));
    unsigned before_callbacks;
    assert(tos_api_subghz_diag_status(id,&status)==ESP_OK);before_callbacks=status.callbacks;
    rmt_rx_done_event_data_t invalid={.received_symbols=bad?NULL:samples,.num_symbols=bad?1:513};
    rx_done(s_channel,&invalid,s_queue);
    host_local_rf_unlock();status=wait_diag_idle(id);
    assert(status.callbacks==before_callbacks+1 && status.staging_drops==1 && status.terminal_error==ESP_ERR_INVALID_SIZE);
    while(tos_api_subghz_diag_read(id,&record,raw,1024)==1)assert(record.event_sequence<=before_callbacks);
    assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  }
  puts("PASS: oversize/null callback rejected before staging; stop flush never publishes a phantom record");

  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(tos_api_subghz_session_stop(id)==ESP_OK);status=wait_diag_idle(id);assert(status.queued>0);
  s_diag_copy_pause=true;s_diag_copy_entered=false;
  pthread_t killer;assert(pthread_create(&killer,NULL,diagnostic_force_stop,NULL)==0);
  assert(tos_api_subghz_diag_read(id,&record,raw,1024)==1);
  assert(pthread_join(killer,NULL)==0 && !tos_subghz_diag_allocated());clean();
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  puts("PASS: force-stop waits for paused record copy; owner detach reclaims all buffers and next session starts");

  for(unsigned fail=1;fail<=2;fail++) {
    s_fault=FAIL_ALLOC;s_allocations=0;s_fail_allocation=fail;
    unsigned recoveries=s_recovers;
    assert(tos_api_subghz_diag_start(&config,&id)==ESP_ERR_NO_MEM && id==0 && s_recovers==recoveries && !tos_subghz_diag_allocated());
  }
  s_fault=NORMAL;s_diag_read_error=true;
  assert(tos_api_subghz_diag_start(&config,&id)!=ESP_OK && id!=0);
  status=wait_diag_idle(id);assert(status.initial_readback_error==ESP_FAIL && status.arms==0);
  s_diag_read_error=false;assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  puts("PASS: ring/staging allocation and checked readback failures start no RMT and retain recoverable cleanup");

  config.mode=0;
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  assert(host_local_rf_lock(100));s_fault=FAIL_RECEIVE;host_local_rf_unlock();
  status=wait_diag_idle(id);assert(status.arm_failures>0 && status.terminal_error==ESP_FAIL);
  s_fault=NORMAL;assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  s_fault=FAIL_DISABLE;assert(tos_api_subghz_session_stop(id)==ESP_ERR_TIMEOUT);
  assert(tos_api_subghz_diag_status(id,&status)==ESP_OK && status.cleanup_failures>0 && tos_subghz_diag_allocated());
  s_fault=NORMAL;status=wait_diag_idle(id);assert(status.cleanup_error==ESP_OK);
  assert(tos_api_subghz_diag_close(id)==ESP_OK);clean();
  assert(tos_api_subghz_diag_start(&config,&id)==ESP_OK);
  tos_api_subghz_cancel_owner((void *)1);wait_phase(TOS_SUBGHZ_SESSION_IDLE);
  for(unsigned i=0;tos_subghz_diag_allocated()&&i<1000;i++)vTaskDelay(SUBGHZ_SESSION_RETRY_MS);
  assert(!tos_subghz_diag_allocated());clean();
  puts("PASS: rearm failure, retained teardown failure and app-owner cancellation preserve storage until producer quiescence");
}
