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

#include "sleep_fixture.h"
#include "power_sleep.c"

static void reset(void) {
  s_manual_requested_at=0;s_manual_reason="Ready";s_manual_error=ESP_OK;s_manual_screen=false;
  s_is_light_enabled=false;s_idle_since=0;s_activity_ms=0;activity=0;
  now_us=1;busy=peer_busy=button=usb=app=battery_bad=false;mounted=true;
  resource_held=power_held=bridge_held=maintenance_held=false;
  peer_requests=peer_resets=0;peer_capable=true;peer_intent=false;
  fail_stage=deep_calls=unmount_calls=cancel_calls=light_calls=0;
}
static void tick(void) {power_sleep_update_ui(true,true,activity,false);power_sleep_process();}
static void elapsed(void) {now_us+=DEEP_IDLE_US;tick();}
int main(void) {
  assert(!power_sleep_take_light_request());
  power_sleep_request_light();
  power_sleep_request_light();
  assert(power_sleep_take_light_request());
  assert(!power_sleep_take_light_request());
  assert(DEEP_IDLE_US == 600000000LL);
  reset();s_light_announced=false;sleep_led_calls=0;
  tick();tick();assert(sleep_led_calls==1);
  usb=true;tick();usb=false;tick();assert(sleep_led_calls==1);
  power_sleep_update_ui(true,false,activity,false);power_sleep_process();
  tick();assert(sleep_led_calls==2);

  reset();tick();assert(s_is_light_enabled);now_us+=DEEP_IDLE_US-1;tick();assert(!deep_calls);
  ++now_us;tick();assert(deep_calls==1 && mounted);
  assert(!resource_held && !power_held && !bridge_held && !maintenance_held);
  for(int stage=1;stage<=10;stage++) {
    reset();fail_stage=stage;tick();elapsed();
    assert(!deep_calls && mounted && !resource_held && !power_held && !bridge_held && !maintenance_held);
  }
  assert(peer_requests==0 && peer_resets==0);
  reset();peer_capable=false;tick();elapsed();assert(!peer_requests && !deep_calls && mounted);
  for(int stage=11;stage<=13;stage++) {
    reset();fail_stage=stage;tick();elapsed();
    assert(peer_requests==1 && !deep_calls && !peer_intent && mounted && !bridge_held);
    assert(peer_resets==(stage==12?0:1));
  }
  reset();tick();elapsed();assert(peer_requests==1 && peer_resets==1 && !peer_intent);
  bool *vetoes[]={&busy,&peer_busy,&button,&usb,&app,&battery_bad};
  for(unsigned i=0;i<sizeof(vetoes)/sizeof(vetoes[0]);i++) {
    reset();tick();now_us+=DEEP_IDLE_US/2;*vetoes[i]=true;tick();
    assert(!s_is_light_enabled && !s_idle_since);
    *vetoes[i]=false;tick();now_us+=DEEP_IDLE_US/2;tick();assert(!deep_calls);
    now_us+=DEEP_IDLE_US/2;tick();assert(deep_calls==1);
  }
  reset();tick();now_us+=DEEP_IDLE_US-1;++activity;tick();assert(!deep_calls && !s_idle_since);
  tick();elapsed();assert(deep_calls==1);
  reset();power_sleep_update_ui(false,true,0,false);power_sleep_process();elapsed();assert(!deep_calls);
  reset();power_sleep_update_ui(true,false,0,false);power_sleep_process();
  now_us+=DEEP_IDLE_US;power_sleep_update_ui(true,false,0,false);power_sleep_process();assert(!deep_calls);
  reset();tick();now_us+=SLEEP_UI_FRESH_US;power_sleep_process();
  assert(!s_is_light_enabled && !s_idle_since && !deep_calls);
  reset();power_sleep_update_ui(true,false,0,false);power_sleep_process();
  now_us+=120000000LL;tick();assert(!deep_calls);
  now_us+=DEEP_IDLE_US-120000000LL;tick();assert(deep_calls==1);
  reset();tick();assert(power_sleep_defer_storage_health());
  now_us+=SLEEP_UI_FRESH_US;assert(!power_sleep_defer_storage_health());
  power_sleep_update_ui(true,false,0,false);assert(!power_sleep_defer_storage_health());
  // Minute-by-minute diagnostics are deferred throughout dark idle.
  reset();tick();
  for(int minute=1;minute<=10;minute++) {
    now_us+=60000000LL;power_sleep_update_ui(true,true,activity,false);
    assert(power_sleep_defer_storage_health());power_sleep_process();
    assert(deep_calls==(minute==10));
  }
  // Manual settings entry does not need the display off or prior light sleep.
  reset();power_sleep_request_deep(true);
  now_us+=MANUAL_SLEEP_DELAY_US;
  power_sleep_update_ui(false,false,activity,true);power_sleep_process();
  assert(deep_calls==1 && !power_sleep_get_status().is_pending);
  assert(!strcmp(power_sleep_get_status().reason,"Deep sleep entry rejected"));
  reset();usb=true;power_sleep_request_deep(true);
  now_us+=MANUAL_SLEEP_DELAY_US;
  power_sleep_update_ui(false,false,activity,true);power_sleep_process();
  assert(!deep_calls && power_sleep_get_status().is_pending);
  assert(!strcmp(power_sleep_get_status().reason,"Unplug USB power"));
  now_us+=MANUAL_SLEEP_WINDOW_US;
  power_sleep_update_ui(false,false,activity,true);power_sleep_process();
  assert(!deep_calls && !power_sleep_get_status().is_pending);
  assert(power_sleep_get_status().error==ESP_ERR_TIMEOUT);
  assert(MANUAL_SLEEP_WINDOW_US==30000000LL);
  reset();power_sleep_request_deep(true);power_sleep_request_deep(false);
  now_us+=MANUAL_SLEEP_DELAY_US;power_sleep_update_ui(false,false,activity,true);
  power_sleep_process();assert(!deep_calls);
  reset();fail_stage=6;power_sleep_request_deep(true);now_us+=MANUAL_SLEEP_DELAY_US;
  power_sleep_update_ui(false,false,activity,true);power_sleep_process();
  assert(!deep_calls && !strcmp(power_sleep_get_status().reason,"SD unmount failed"));
  puts("PASS: sleep vetoes, continuous 10-minute idle, activity reset, admission/flush/wake failures and unwind");
}
