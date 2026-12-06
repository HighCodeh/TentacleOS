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
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "battery_service.c"
#include "voltage_curve.h"

static jmp_buf done;
static bq25896_telem_t input;
static bq27220_sample_t gauge;
static esp_err_t read_error, gauge_error;
static void (*after_poll)(void);
static int enables, disables;
static bool drop_after_enable, fail_control, fail_lab_enable, independent_voltage;
static int64_t now_us;
int64_t esp_timer_get_time(void) { return now_us; }

static led_power_state_t power_state;
static bool usb_power_valid;
static usb_power_snapshot_t usb_power_snap;
void vTaskDelay(int ticks) {
 now_us += (int64_t)ticks * 1000;
 if (after_poll != NULL) after_poll();
 else longjmp(done, 1);
}
void vTaskDelete(void *task) { (void)task; }
int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,int stack,void *arg,int priority,void *handle,int core) {
 (void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;return pdPASS;
}
const char *esp_err_to_name(esp_err_t err) {(void)err;return "mock";}
esp_err_t bq25896_read_telemetry(bq25896_telem_t *out) {*out=input;out->soc=bq25896_get_battery_percentage(input.vbat_mv);return read_error;}
esp_err_t bq27220_read_sample(bq27220_sample_t *out) {*out=gauge;if(!independent_voltage)out->voltage_mv=input.vbat_mv;return gauge_error;}
esp_err_t bq27220_read_electrical(bq27220_sample_t *out) {return bq27220_read_sample(out);}
esp_err_t bq25896_set_charge_enable_for_profile(bool enabled, power_profile_charge_t profile) {
 assert(power_profile_charge_min_mv(profile)>0);
 if (fail_control) return ESP_FAIL;
 if(enabled)++enables;else ++disables;
 input.charge_enabled=enabled;
 if(enabled && drop_after_enable) {
   input.vbat_mv=2984;input.is_recovery_required=true;
 }
 return ESP_OK;
}
esp_err_t bq25896_stop_charge(void) {++disables;input.charge_enabled=false;return ESP_OK;}
esp_err_t bq25896_reapply_runtime_config(void) {return ESP_OK;}
esp_err_t bq25896_set_profile_current_limit(uint16_t requested_ma, power_profile_charge_t profile) {
 (void)requested_ma; (void)profile; return ESP_OK;
}
esp_err_t bq25896_prepare_charge_input(bool *changed) {*changed=false;return ESP_OK;}
esp_err_t bq25896_restore_confirmed_604858(void) {return ESP_OK;}
esp_err_t bq25896_configure_lab_charge(bool enabled) {
 input.charge_enabled=false;
 if (enabled && fail_lab_enable) {
  input.charging=false;
  input.chg=CHARGE_STATUS_NOT_CHARGING;
  return ESP_FAIL;
 }
 input.charge_current_limit_ma=enabled ? 960 : 384;
 return ESP_OK;
}
bool usb_power_get(usb_power_snapshot_t *out_snapshot) {
 if (!usb_power_valid || out_snapshot==NULL) return false;
 *out_snapshot=usb_power_snap;
 return true;
}

bool bq25896_is_present(void) {return true;}
void led_set_power_state(led_power_state_t state) {power_state=state;}
void led_signal_info(void) {}
void led_signal_warning(void) {}
static void poll(void) {
 if(!setjmp(done)) battery_pack_task(NULL);
}
static unsigned sequence_step;
static void check_sequence(void) {
 if (sequence_step == 184) {
  assert(s_snap.soc == -1 && !s_snap.is_soc_estimated);
 } else {
  assert(s_snap.valid && s_snap.present && s_snap.soc == 50 && s_snap.is_soc_estimated);
  assert(s_charge.soc == 50 && !s_charge.gauge_valid);
 }
 switch (sequence_step++) {
  case 0: input.vbat_mv=3900;input.power_good=true;input.charging=true;break;
  case 60: input.vbat_mv=3700;input.power_good=false;input.charging=false;break;
  case 180: input.adc_valid=false;break;
  case 181: input.adc_valid=true;break;
  case 182: gauge_error=ESP_FAIL;break;
  case 183: input.vbat_mv=2304;break;
  case 184: input.vbat_mv=3700;break;
  case 185: longjmp(done, 1);break;
 }
}
int main(void) {
 assert(battery_service_capacity_mah()==2450);
 assert(!strcmp(battery_service_profile_get()->id,"generic_2450"));
 assert(battery_service_set_profile("generic_2000")==ESP_OK && battery_service_capacity_mah()==2000);
 assert(battery_service_profile_get()->nominal_mv==3700);
 assert(battery_service_profile_get()->specified_recovery_ma==0);
 assert(battery_service_set_profile("invalid")==ESP_ERR_INVALID_ARG && battery_service_capacity_mah()==2000);
 assert(battery_service_set_profile(NULL)==ESP_ERR_INVALID_ARG);
 assert(battery_service_set_profile("knlypow_604858")==ESP_OK);
 assert(battery_service_profile_get()->specified_recovery_ma==20);
 assert(battery_service_set_profile("generic_2450")==ESP_OK && battery_service_capacity_mah()==2450);
 assert(!battery_service_profile_at(UINT32_MAX));
 assert(!battery_service_profile_at(3));
 assert(battery_service_set_profile("knlypow_504858")==ESP_ERR_INVALID_ARG);
 s_mtx=(void*)1;s_charge_control=(void*)2;s_started=true;
 input=(bq25896_telem_t){.adc_valid=true,.power_good=true,.vbat_mv=3024,
    .ts_milli_pct=55000,.charge_current_limit_ma=384,.charge_voltage_limit_mv=4176};
 gauge=(bq27220_sample_t){.voltage_mv=3038,.design_mah=3000,.full_mah=3000,
   .remaining_mah=139,.soc_pct=5,.current_ma=0};
 for (uint32_t i=0;battery_service_profile_at(i);++i) {
   assert(battery_service_set_profile(battery_service_profile_at(i)->id)==ESP_OK);
   poll();assert(s_snap.valid && s_snap.present && s_snap.vbus_present && s_snap.soc==0 && s_snap.is_soc_estimated);
   assert(s_charge.current_valid && !s_charge.gauge_valid);
   if (!strcmp(battery_service_profile_get()->id,"knlypow_604858")) {
     assert(input.charge_enabled && enables==1);
     assert(!strcmp(s_charge.status,"Charge enabled - waiting"));
   } else {
     assert(!input.charge_enabled && !enables && power_state==LED_POWER_BLOCKED);
     assert(!strcmp(s_charge.status,"Battery voltage too low"));
   }
 }
 assert(battery_service_set_profile("generic_2450")==ESP_OK);
 poll();assert(!input.charge_enabled && disables==1);
 assert(battery_service_set_profile("knlypow_604858")==ESP_OK);
 input.vbat_mv=3000;poll();assert(!input.charge_enabled);
 assert(!strcmp(s_charge.status,"Low cell: recovery unsupported"));
 input.vbat_mv=3024;input.is_recovery_required=true;poll();assert(!input.charge_enabled);
 assert(!strcmp(s_charge.status,"Low cell: recovery unsupported"));
 assert(battery_service_request_charge(false)==ESP_OK);poll();
 assert(battery_service_request_charge(true)==ESP_OK);poll();assert(!input.charge_enabled);
 assert(battery_service_set_profile("generic_2000")==ESP_OK);
 input.vbat_mv=3700;poll();assert(!input.charge_enabled);
 input.is_recovery_required=false; // A new boot in the driver fixture, not a runtime reset API.
 assert(battery_service_set_profile("knlypow_604858")==ESP_OK);
 input.vbat_mv=3024;drop_after_enable=true;poll();
 assert(!input.charge_enabled && s_charge.valid && input.is_recovery_required);
 assert(!strcmp(s_charge.status,"Low cell: recovery unsupported"));
 drop_after_enable=false;input.is_recovery_required=false;input.vbat_mv=3024;
 fail_control=true;poll();assert(!s_charge.valid && !input.charge_enabled);
 assert(!strcmp(s_charge.status,"Charge control failed"));
 fail_control=false;poll();assert(s_charge.valid && input.charge_enabled);
 assert(battery_service_request_charge(false)==ESP_OK);poll();
 assert(!input.charge_enabled && !strcmp(s_charge.status,"Charging paused"));
 assert(battery_service_request_charge(true)==ESP_OK);poll();assert(input.charge_enabled);
 assert(battery_service_set_profile("generic_2450")==ESP_OK);poll();assert(!input.charge_enabled);
 enables=disables=0;
 input.vbat_mv=3600;gauge.voltage_mv=3600;input.charging=true;input.chg=CHARGE_STATUS_FAST_CHARGE;
 poll();assert(enables==1 && s_snap.charging && s_snap.soc==40 && s_snap.is_soc_estimated);
 assert(power_state==LED_POWER_CHARGING);
 gauge.design_mah=2000;gauge.full_mah=2000;gauge.soc_pct=40;
 poll();assert(s_snap.soc==40 && !s_charge.gauge_valid && s_snap.is_soc_estimated);
 gauge.design_mah=2450;gauge.full_mah=2450;
 poll();assert(s_snap.soc==40 && !s_charge.gauge_valid && s_snap.is_soc_estimated); // Capacity alone is not calibration.
 input.charge_current_limit_ma=448;poll();assert(!input.charge_enabled && disables==1);
 input.charge_current_limit_ma=384;input.vbat_mv=2990;input.charge_enabled=true;
 input.charging=false;input.chg=CHARGE_STATUS_NOT_CHARGING;poll();assert(!input.charge_enabled);
 input.vbat_mv=3600;input.ts_milli_pct=49000;poll();assert(enables==1);
 input.ts_milli_pct=55000;input.fault_live=8;poll();assert(enables==1);
 input.fault_live=0;input.otg_enabled=true;poll();assert(enables==1);
 input.otg_enabled=false;input.adc_valid=false;poll();assert(s_snap.valid && s_snap.voltage_from_gauge && enables==1);
 assert(!input.charge_enabled && !strcmp(s_charge.status,"Battery reading unavailable"));
 input.adc_valid=true;read_error=ESP_FAIL;poll();assert(!s_snap.valid && !s_snap.charging && s_snap.soc==-1);
 read_error=ESP_OK;input.power_good=false;input.vbat_mv=3100;gauge.design_mah=3000;
 poll();assert(s_snap.valid && s_snap.low && s_snap.soc==0 && s_snap.is_soc_estimated && power_state==LED_POWER_LOW);
 input.vbat_mv=3700;poll();assert(!s_snap.low && s_snap.soc==50 && power_state==LED_POWER_OFF);
 input.power_good=true;s_charge_requested=false;poll();assert(enables==1);
 input=(bq25896_telem_t){.adc_valid=true,.vbat_mv=3700,.ts_milli_pct=55000,
    .charge_current_limit_ma=384,.charge_voltage_limit_mv=4176};
 gauge.soc_pct=99;s_charge_requested=true;after_poll=check_sequence;poll();after_poll=NULL;
 assert(sequence_step==186);
 assert(battery_service_set_profile("knlypow_604858")==ESP_OK);
 input.power_good=true;input.adc_valid=true;input.vbat_mv=3700;
 for (unsigned reason=0;reason<5;++reason) {
  assert(battery_service_set_lab_charge(true)==ESP_OK);
  poll();assert(battery_service_lab_charge_enabled() && input.charge_enabled);
  assert(input.charge_current_limit_ma==960);
  switch(reason) {
   case 0: input.power_good=false;break;
   case 1: input.adc_valid=false;break;
   case 2: input.fault_live=8;break;
   case 3: assert(battery_service_request_charge(false)==ESP_OK);break;
   case 4: assert(battery_service_set_profile("generic_2000")==ESP_OK);break;
  }
  poll();assert(!battery_service_lab_charge_enabled());
  assert(input.charge_current_limit_ma==384);
  input.power_good=true;input.adc_valid=true;input.fault_live=0;
  assert(battery_service_set_profile("knlypow_604858")==ESP_OK);
 }
 assert(battery_service_set_lab_charge(true)==ESP_OK);
 assert(battery_service_set_lab_charge(false)==ESP_OK);
 assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 // Auto turbo activates on 900 mA input for knlypow_604858 and falls back on 500 mA or VINDPM.
 usb_power_valid=true;
 usb_power_snap=(usb_power_snapshot_t){.is_source_valid=true,.is_attached=true,.advertised_ma=1500,.applied_ma=900};
 input.power_good=false;poll(); // Clear manual-off override on unplug.
 input.power_good=true;input.charging=true;input.chg=CHARGE_STATUS_FAST_CHARGE;
 input.input_current_limit_ma=500;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 // Stale/missing USB-C snapshot must veto turbo even if IINLIM retained 900 mA.
 input.input_current_limit_ma=900;
 usb_power_valid=false;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 usb_power_valid=true;
 usb_power_snap.advertised_ma=500;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 usb_power_snap.advertised_ma=1500;
 poll();assert(battery_service_lab_charge_enabled() && input.charge_current_limit_ma==960 && input.charge_enabled);
 assert(!strcmp(s_charge.status,"Charging with selected limit"));
 // Losing USB-C source validity drops back to 384 mA even if IINLIM stayed 900 mA.
 usb_power_snap.is_source_valid=false;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384 && input.charge_enabled);
 usb_power_snap.is_source_valid=true;
 poll();assert(battery_service_lab_charge_enabled() && input.charge_current_limit_ma==960);
 input.input_current_limit_ma=500;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384 && input.charge_enabled);
 input.input_current_limit_ma=900;
 poll();assert(battery_service_lab_charge_enabled() && input.charge_current_limit_ma==960);
 input.input_voltage_dpm=true;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 input.input_voltage_dpm=false;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384); // Cooldown prevents oscillation.
 input.power_good=false;poll();
 // Failed turbo enable must propagate error, refresh telemetry, and not publish valid/Charging.
 fail_lab_enable=true;
 input.power_good=true;input.charging=true;input.chg=CHARGE_STATUS_FAST_CHARGE;input.charge_enabled=true;
 poll();
 assert(!battery_service_lab_charge_enabled() && !s_charge.valid && !s_snap.charging);
 assert(!input.charge_enabled && !s_charge.charger.charging && !strcmp(s_charge.status,"Turbo charge enable failed"));
 fail_lab_enable=false;
 input.power_good=false;poll();
 input.power_good=true;input.charging=true;input.chg=CHARGE_STATUS_FAST_CHARGE;
 input.ico_enabled=true;input.ico_optimized=true;input.effective_input_limit_ma=500;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 input.effective_input_limit_ma=900;
 poll();assert(battery_service_lab_charge_enabled() && input.charge_current_limit_ma==960);
 assert(battery_service_set_lab_charge(false)==ESP_OK);
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 assert(battery_service_set_profile("generic_2450")==ESP_OK);
 input.power_good=false;poll();input.power_good=true;
 poll();assert(!battery_service_lab_charge_enabled() && input.charge_current_limit_ma==384);
 puts("PASS: lab charge lifecycle, USB loss, invalid ADC, fault, pause and profile change");
 independent_voltage=true;gauge_error=ESP_OK;input.vbat_mv=2304;gauge.voltage_mv=3340;
 input.adc_valid=true;input.power_good=false;input.charging=false;poll();
 assert(s_snap.present && s_snap.valid && s_snap.voltage_from_gauge && s_snap.vbat_mv==3340);
 assert(!s_snap.low && !input.charge_enabled);
 battery_snapshot_t snapshot;
 battery_charge_snapshot_t charge;
 assert(battery_service_get(&snapshot) && battery_service_get_charge(&charge));
 now_us+=BATTERY_SAMPLE_MAX_AGE_US;
 assert(!battery_service_get(&snapshot) && !snapshot.valid && snapshot.soc==-1);
 assert(!battery_service_get_charge(&charge) && !charge.current_valid);
 gauge_error=ESP_FAIL;input.vbat_mv=3664;poll();
 assert(s_snap.valid && s_snap.vbat_mv==3664 && !s_snap.voltage_from_gauge);
 input.vbat_mv=2304;poll();assert(!s_snap.present && s_snap.soc==-1);
 puts("PASS: V203 voltage estimate, USB transition filtering, invalid/missing/gauge-failed samples, independent charge guards and low-cell alerts");
}
