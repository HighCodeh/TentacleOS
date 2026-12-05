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

#include "uhf_keyboard.h"
#include "uhf_protocol.h"
#include "usb_uhf.h"
#include "husb320.h"
#include "battery_service.h"

#define TEST_SECOND_US 1000000LL
#define TEST_BOOST_DELAY_US 35000LL
#define TEST_SETTLE_US 350000LL
#define TEST_SETTLE_CC_US 50000LL
#define TEST_BENCH_DURATION_US 10000000LL
#define TEST_TEARDOWN_DELAY_US 500000LL

static const char *s_worker_case;
static int s_awake, s_phy, s_allocations, s_host, s_role, s_route, s_deletes;
static int s_power_enables, s_power_off_attempts, s_usb_stops, s_stop_commands;
static int s_reader_queries, s_acquisition_steps;
static int s_route_calls, s_host_starts, s_usb_polls, s_settle_cc_checks;
static unsigned s_charge_reads;
static int64_t s_power_attempt_us, s_power_ready_us, s_power_off_us, s_route_us, s_host_us;
static int64_t s_last_settle_cc_us;
static int64_t s_first_charge_us;
static bool s_is_powered, s_is_connected, s_report_ready;
static bool s_phase_event;
static void test_worker(const char *scenario);

static bool worker_case(const char *name) { return s_worker_case && strcmp(s_worker_case, name) == 0; }
static bool physical_reconnect_case(void) { return worker_case("worker_physical_reconnect") || worker_case("worker_1400_physical_reconnect"); }
static bool phase_case(const char *event, const char *phase) {
  char name[64];
  snprintf(name,sizeof(name),"worker_%s_%s",event,phase);
  return worker_case(name);
}
static void led_signal_warning(void) {}
static void vTaskDelay(uint32_t ticks) {
  assert(ticks > 0);s_clock_us += ticks * 1000;
  if ((worker_case("worker_no_attempt") && s_clock_us >= 3 * TEST_SECOND_US) ||
      (worker_case("worker_normal_1400") && s_is_powered && s_clock_us-s_power_attempt_us>=12*TEST_SECOND_US) ||
      (phase_case("cancel","settle") && s_is_powered && !s_route &&
       s_clock_us - s_power_ready_us >= 100000)) {
    s_phase_event=true;uhf_service_stop();
  }
  assert(s_clock_us < 30 * TEST_SECOND_US);
}
static void vTaskDeleteWithCaps(void *task) {
  assert(task == NULL && !uhf_service_running());
  s_deletes++;
}
static void *heap_caps_malloc(size_t size, uint32_t caps) {
  assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  void *allocation = calloc(1, size);
  assert(allocation != NULL);
  s_allocations++;
  return allocation;
}
static void tracked_free(void *allocation) {
  if (allocation != NULL) { assert(s_allocations > 0); s_allocations--; }
  free(allocation);
}
static esp_err_t power_manager_no_sleep_acquire(void) { s_awake++; return ESP_OK; }
static void power_manager_no_sleep_release(void) { assert(s_awake-- == 1); }
static bool busb_host_claim(void) { s_phy++; return true; }
static void busb_host_release(void) { assert(s_phy-- == 1); }
bool battery_service_get(battery_snapshot_t *battery) {
  *battery = (battery_snapshot_t){.valid = true};
  return true;
}
bool battery_service_get_charge(battery_charge_snapshot_t *battery) {
  if(!s_charge_reads) s_first_charge_us=s_clock_us;
  s_charge_reads++;
  *battery = (battery_charge_snapshot_t){.valid = true, .voltage_valid = true,
      .sampled_at_us = s_clock_us, .battery_voltage_mv = 3900};
  if ((worker_case("worker_guard_boost") && (s_host || power_only_task()) && s_clock_us-s_power_attempt_us>=TEST_SECOND_US) ||
      (phase_case("fault","settle") && s_is_powered && s_clock_us-s_power_ready_us>=100000) ||
      (phase_case("fault","route") && s_route) || (phase_case("fault","host") && s_host) ||
      (worker_case("worker_fault_delayed_route") && s_route) ||
      (worker_case("worker_fault_delayed_host") && s_host) ||
      (worker_case("worker_old_cached_fault") && s_clock_us<s_power_ready_us+TEST_SECOND_US)) {
    s_phase_event=true;
    battery->battery_voltage_mv = 3944;
    battery->charger.boost_fault = true;
    battery->charger.fault_latched = battery->charger.fault = 0x40;
    battery->status = "cached boost fault";
  }
  return true;
}
static esp_err_t enter_source(void) {
  s_role++;
  if(phase_case("cancel","source")) { s_phase_event=true;uhf_service_stop(); }
  return ESP_OK;
}
bool husb320_host_mode(void) { return s_role != 0; }
static esp_err_t usb_mux_set_host(bool enabled) {
  assert(!power_only_task());
  assert(enabled && s_is_powered && !s_host);
  assert(s_clock_us >= s_power_ready_us + TEST_SETTLE_US);
  assert(!bench_task() || s_clock_us < s_power_attempt_us + TEST_BENCH_DURATION_US);
  s_route_calls++;s_route_us=s_clock_us;
  if(worker_case("worker_route_retry") && s_route_calls<4) return ESP_ERR_INVALID_STATE;
  if(worker_case("worker_route_failure")) return ESP_FAIL;
  if(phase_case("cancel","route")) { s_phase_event=true;uhf_service_stop(); }
  if(phase_case("deadline","route")) { s_phase_event=true;s_clock_us=s_power_attempt_us+TEST_BENCH_DURATION_US; }
  if(worker_case("worker_fault_delayed_route")) s_clock_us=s_power_ready_us+TEST_SECOND_US;
  s_route++;return ESP_OK;
}
static bool usb_mux_is_native(void) { assert(!power_only_task());return s_route != 0; }
esp_err_t husb320_host_attached(bool *attached) {
  if(phase_case("cancel","cc") && !s_power_enables) { s_phase_event=true;uhf_service_stop(); }
  if(s_is_powered && !s_route) {
    if(s_last_settle_cc_us) assert(s_clock_us-s_last_settle_cc_us <=
        (power_only_task() ? 100000 : TEST_SETTLE_CC_US));
    s_last_settle_cc_us=s_clock_us;s_settle_cc_checks++;
  }
  bool settle_detach=phase_case("detach","settle") && s_is_powered &&
      s_clock_us-s_power_ready_us >= 100000;
  bool route_detach=phase_case("detach","route") && s_route;
  bool host_detach=phase_case("detach","host") && s_host;
  if(settle_detach || route_detach || host_detach) s_phase_event=true;
  *attached = !worker_case("worker_no_attempt") &&
      !settle_detach && !route_detach && !host_detach &&
      !(physical_reconnect_case() && s_power_enables==1 &&
        s_clock_us>=3*TEST_SECOND_US && s_clock_us<3500000) &&
      !(worker_case("worker_detach") && s_power_enables &&
        s_clock_us - s_power_attempt_us >= 2 * TEST_SECOND_US);
  return ESP_OK;
}
esp_err_t husb320_host_diagnostic_get(husb320_host_diagnostic_t *out) {
  *out = (husb320_host_diagnostic_t){0};
  return ESP_OK;
}
const char *husb320_host_reason_name(husb320_host_reason_t reason) {
  (void)reason;
  return "mock";
}
esp_err_t bq25896_host_power_with_limit(bool enable, uint16_t current) {
  assert(enable && current == s_task_current_ma && !s_route && !s_host);
  assert(s_power_enables++ == (int)(physical_reconnect_case() && s_usb_stops==1));
  s_last_settle_cc_us=0;
  s_power_attempt_us = s_clock_us;
  s_clock_us += phase_case("deadline","boost") ? TEST_BENCH_DURATION_US+TEST_BOOST_DELAY_US :
      phase_case("deadline","settle") ? TEST_BENCH_DURATION_US-200000 : TEST_BOOST_DELAY_US;
  if (worker_case("worker_boost_failure"))
    return ESP_ERR_INVALID_STATE;
  s_is_powered = true;
  s_power_ready_us=s_clock_us;
  if(phase_case("cancel","boost")) { s_phase_event=true;uhf_service_stop(); }
  return ESP_OK;
}
esp_err_t bq25896_host_power(bool enable) {
  assert(!enable);
  s_power_off_attempts++;
  if (worker_case("worker_cleanup_retry") && s_power_off_attempts == 1)
    return ESP_ERR_TIMEOUT;
  s_is_powered = false;
  s_power_off_us = s_clock_us;
  return ESP_OK;
}
esp_err_t bq25896_host_diagnostic_get(bq25896_host_diagnostic_t *out) {
  *out = (bq25896_host_diagnostic_t){.battery_mv = 3900, .fault_live = 0x40};
  return ESP_OK;
}
const char *bq25896_host_stage_name(bq25896_host_stage_t stage) { (void)stage; return "boost-check"; }
static esp_err_t power_off(void) { return bq25896_host_power(false); }
static esp_err_t restore_route(void) { assert(!power_only_task() && !s_is_powered && !s_host && s_route_calls>0);s_route=0;return ESP_OK; }
static esp_err_t restore_role(void) { assert(!s_is_powered && s_role-- == 1); return ESP_OK; }
static esp_err_t send_stop(void) { assert(!power_only_task());s_stop_commands++; return ESP_OK; }
static void tag_received(const char *text, void *ctx) { (void)text; (void)ctx; }
static void protocol_event(const uhf_protocol_event_t *event, void *ctx) { (void)event; (void)ctx; }
static esp_err_t acquisition_step(uhf_acquisition_t *acquisition, bool paused, int64_t now) {
  assert(!power_only_task());
  (void)acquisition; (void)paused; (void)now;
  assert(s_is_powered && (!bench_task() || s_clock_us < s_power_attempt_us + TEST_BENCH_DURATION_US));
  s_acquisition_steps++;
  return ESP_OK;
}

esp_err_t usb_uhf_start(void) {
  assert(!power_only_task());
  assert(s_is_powered && s_route==1 && !s_host);
  assert(s_clock_us >= s_route_us && (!bench_task() || s_clock_us < s_power_attempt_us+TEST_BENCH_DURATION_US));
  s_host++;s_host_starts++;s_host_us=s_clock_us;
  if(physical_reconnect_case() && s_host_starts==2) uhf_service_stop();
  if(phase_case("cancel","host")) { s_phase_event=true;uhf_service_stop(); }
  if(phase_case("deadline","host")) { s_phase_event=true;s_clock_us=s_power_attempt_us+TEST_BENCH_DURATION_US; }
  if(worker_case("worker_fault_delayed_host")) s_clock_us=s_power_ready_us+TEST_SECOND_US;
  return worker_case("worker_usb_failure") ? ESP_FAIL : ESP_OK;
}
esp_err_t usb_uhf_poll(void) {
  assert(!power_only_task());
  assert(s_host==1 && s_route==1 && s_is_powered);s_usb_polls++;
  if (worker_case("worker_blocked_poll"))
    s_clock_us += TEST_BENCH_DURATION_US;
  assert(s_clock_us < 30 * TEST_SECOND_US);
  return ESP_OK;
}
void usb_uhf_get_status(usb_uhf_status_t *status) {
  assert(!power_only_task());
  assert(s_host==1 && s_route==1 && !worker_case("worker_blocked_poll"));
  bool connected = s_is_powered && (worker_case("worker_reconnect") || worker_case("worker_cleanup_retry"));
  if (worker_case("worker_reconnect")) {
    int64_t elapsed = s_clock_us - s_power_attempt_us;
    if (elapsed >= 2 * TEST_SECOND_US && elapsed < 4 * TEST_SECOND_US)
      connected = false;
  }
  if (connected && !s_is_connected)
    s_report_ready = true;
  s_is_connected = connected;
  *status = (usb_uhf_status_t){.is_connected = connected, .generation = 1,
      .vid = USB_UHF_VID, .pid = USB_UHF_PID};
}
bool usb_uhf_read(usb_uhf_report_t *report) {
  assert(!power_only_task());
  assert(s_host==1);
  if (!s_report_ready)
    return false;
  s_report_ready = false;
  *report = (usb_uhf_report_t){.kind = USB_UHF_REPORT_VENDOR, .length = 1, .generation = 1};
  return true;
}
esp_err_t usb_uhf_command(const uint8_t *bytes, size_t length) {
  assert(!power_only_task());
  assert(s_host==1 && s_route==1);
  assert(bytes != NULL && length == UHF_PROTOCOL_REPORT_BYTES);
  assert(s_is_powered && (!bench_task() || s_clock_us < s_power_attempt_us + TEST_BENCH_DURATION_US));
  s_reader_queries++;
  return ESP_OK;
}
esp_err_t usb_uhf_stop(void) {
  assert(!power_only_task());
  assert(!s_is_powered && s_power_off_attempts > 0 && s_host-- == 1);
  s_usb_stops++;
  s_clock_us += TEST_TEARDOWN_DELAY_US;
  return ESP_OK;
}
void uhf_keyboard_init(uhf_keyboard_t *parser, uhf_keyboard_line_cb_t callback, void *ctx) {
  memset(parser, 0, sizeof(*parser)); parser->on_line = callback; parser->ctx = ctx;
}
void uhf_keyboard_reset(uhf_keyboard_t *parser, bool boundary) { (void)boundary; parser->used = 0; }
void uhf_keyboard_feed(uhf_keyboard_t *parser, const uint8_t *report, size_t length) {
  (void)parser; (void)report; (void)length; assert(false);
}
esp_err_t uhf_protocol_init(uhf_protocol_t *parser, uhf_protocol_event_cb_t callback, void *ctx) {
  memset(parser, 0, sizeof(*parser)); parser->on_event = callback; parser->ctx = ctx; return ESP_OK;
}
void uhf_protocol_reset(uhf_protocol_t *parser) { parser->used = 0; }
esp_err_t uhf_protocol_feed(uhf_protocol_t *parser, const uint8_t *data, size_t length) {
  assert(data != NULL && length == 1);
  ((uhf_acquisition_t *)parser->ctx)->has_identity = true;
  return ESP_OK;
}
esp_err_t uhf_protocol_encode_reader_info(uint8_t out[UHF_PROTOCOL_REPORT_BYTES]) {
  memset(out, 0, UHF_PROTOCOL_REPORT_BYTES); return ESP_OK;
}
