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

static void bounded_mode(bounded_mode_t mode) {
  s_fault=NORMAL;s_stopped=false;s_bounded_mode=mode;s_bounded_events=0;
  s_bounded_input_stopped=false;s_bounded_started=esp_timer_get_time();
}
static void test_bounded_stream(void) {
  tos_subghz_signal_t signal;int32_t raw[1024];
  bounded_mode(BOUNDED_NOISE_THEN_SIGNAL);
  assert(tos_api_subghz_receive(&signal,433920000,3,100)==ESP_OK&&signal.decoded&&signal.value==42);
  assert(s_bounded_events>=3&&esp_timer_get_time()-s_bounded_started<100000);clean();
  bounded_mode(BOUNDED_NOISE_ONLY);
  assert(tos_api_subghz_receive(&signal,433920000,3,20)==ESP_OK&&!signal.decoded);
  assert(esp_timer_get_time()-s_bounded_started>=20000&&s_bounded_events>1);
  assert(tos_api_subghz_get_raw(raw,1024)==6&&raw[0]==300);clean();
  int32_t *previous=s_last_raw;int32_t old_raw[6];memcpy(old_raw,previous,sizeof(old_raw));
  const bounded_mode_t failures[]={BOUNDED_CANCEL_CONTEXT,BOUNDED_CANCEL_OWNER,BOUNDED_FATAL,BOUNDED_CANCEL_CLEANUP};
  for(unsigned i=0;i<sizeof(failures)/sizeof(*failures);++i){
    bounded_mode(failures[i]);esp_err_t error=tos_api_subghz_receive(&signal,433920000,3,20);
    assert(error==(failures[i]==BOUNDED_FATAL?ESP_FAIL:ESP_ERR_INVALID_STATE));
    assert(signal.freq_hz==0&&s_last_raw==previous&&!memcmp(previous,old_raw,sizeof(old_raw))&&s_bounded_owner==NULL);
    s_stopped=false;clean();
  }
  bounded_mode(BOUNDED_FOREIGN_CANCEL);
  assert(tos_api_subghz_receive(&signal,433920000,3,100)==ESP_OK&&signal.decoded);clean();
  bounded_mode(BOUNDED_DELAYED_DECODE);
  assert(tos_api_subghz_receive(&signal,433920000,3,10)==ESP_OK&&signal.decoded&&s_bounded_input_stopped);
  assert(esp_timer_get_time()-s_bounded_started>=10000);clean();
  bounded_mode(BOUNDED_FINAL_FRAGMENT);
  assert(tos_api_subghz_receive(&signal,433920000,3,10)==ESP_OK&&signal.decoded);
  assert(esp_timer_get_time()-s_bounded_started>=10000&&tos_api_subghz_get_raw(raw,1024)==6);clean();
  previous=s_last_raw;bounded_mode(BOUNDED_CANCEL_FINISH);
  assert(tos_api_subghz_receive(&signal,433920000,3,10)==ESP_ERR_INVALID_STATE&&signal.freq_hz==0);
  assert(s_last_raw==previous);s_stopped=false;clean();
  bounded_mode(BOUNDED_NONE);s_fault=RX_TIMEOUT;
  assert(tos_api_subghz_receive(&signal,433920000,3,10)==ESP_ERR_TIMEOUT&&signal.freq_hz==0);
  assert(s_last_raw==previous&&esp_timer_get_time()-s_bounded_started>=10000);clean();
  previous=s_last_raw;bounded_mode(BOUNDED_DECODE_TIMEOUT);
  assert(tos_api_subghz_receive(&signal,433920000,3,1)==ESP_ERR_TIMEOUT&&signal.freq_hz==0);
  assert(s_last_raw==previous&&esp_timer_get_time()-s_bounded_started<5000000);clean();
  bounded_mode(BOUNDED_PHYSICAL);
  assert(tos_api_subghz_receive(&signal,433920000,3,200)==ESP_OK&&signal.decoded&&signal.value==0xa1b2c3&&signal.bit_count==24);
  assert(s_bounded_events>=16&&s_rmt_partial&&tos_api_subghz_get_raw(raw,1024)==1024);
  assert(!memcmp(raw,SUBGHZ_BOUNDED_EXPECTED,sizeof(raw)));clean();
  bounded_mode(BOUNDED_NONE);
  puts("PASS: synchronous partial RX waits beyond noise, physical FSK window1024 after continuous callbacks, deadline/finalize, context/owner cancellation, foreign-owner immunity, generic fatal, late-cancel RAW rollback");
}
