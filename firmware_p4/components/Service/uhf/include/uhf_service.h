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

#ifndef UHF_SERVICE_H
#define UHF_SERVICE_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define UHF_MAX_TAGS            64U
#define UHF_TAG_BYTES           129U
#define UHF_DETAIL_BYTES        64U
#define UHF_VENDOR_BYTES        64U
#define UHF_HOST_DEFAULT_MA     500U
#define UHF_HOST_TRIAL_MA       750U
#define UHF_HOST_A7_MA          1400U
#define UHF_HOST_BENCH_MA       1200U
#define UHF_HOST_PROBE_BENCH_MA UHF_HOST_A7_MA
#define UHF_BENCH_DURATION_MS   10000U

typedef enum {
  UHF_STATE_IDLE = 0,
  UHF_STATE_UNPLUG,
  UHF_STATE_WAIT,
  UHF_STATE_SETUP,
  UHF_STATE_LIVE,
  UHF_STATE_STOPPING,
  UHF_STATE_ERROR,
  UHF_STATE_COUNT
} uhf_state_t;

typedef struct {
  uint32_t reads, first_seen_ms, last_seen_ms;
  char text[UHF_TAG_BYTES];
  uint8_t reserved[3];
} uhf_tag_t;

typedef struct {
  uint32_t state;
  int32_t error;
  uint32_t sequence, total_reads, stored_tags, dropped_tags, malformed_reports;
  uint32_t report_count, elapsed_ms, last_read_age_ms;
  uint16_t usb_vid, usb_pid;
  uint8_t connected, running, paused, vendor_ready;
  uint32_t vendor_report_count;
  uint8_t last_vendor_len, reserved[3];
  uint8_t last_vendor[UHF_VENDOR_BYTES];
  char detail[UHF_DETAIL_BYTES];
  uhf_tag_t tags[UHF_MAX_TAGS];
} uhf_snapshot_t;

/* Native diagnostics only; not part of the .hb ABI. session_ma retains the
 * latest session's fixed limit. Persistence requires an explicit save. */
typedef struct {
  uint16_t selected_ma, session_ma, persisted_ma, bench_current_ma;
  bool has_persisted, bench_armed, bench_session;
  bool bench_power_only, session_power_only;
  uint32_t bench_elapsed_ms;
} uhf_power_config_t;

typedef enum {
  UHF_GUARD_NONE = 0,
  UHF_GUARD_OK,
  UHF_GUARD_SNAPSHOT,
  UHF_GUARD_VOLTAGE,
  UHF_GUARD_STALE,
  UHF_GUARD_LOW_BATTERY,
  UHF_GUARD_BOOST,
  UHF_GUARD_THERMAL,
  UHF_GUARD_COUNT
} uhf_guard_reason_t;

/* Native-only copy of the exact cached sample used by the periodic guard.
 * No new ADC/I2C transaction is performed. Cleared on start, retained on stop. */
typedef struct {
  uint32_t sequence;
  int64_t checked_at_us, sampled_at_us, age_us;
  uhf_guard_reason_t reason;
  bool get_ok, valid, voltage_valid, voltage_from_gauge, gauge_valid, adc_valid;
  bool boost_fault, thermal_regulation, vbus_good, power_good, charge_enabled;
  bool otg_enabled, hiz_enabled, recovery_required, current_valid;
  uint16_t battery_mv, charger_mv, vbus_mv, boost_limit_ma;
  int16_t current_ma;
  uint8_t raw_status, fault_latched, fault_live, fault, vbus, ntc_state;
  uint8_t raw_adc_control, raw_power_control, raw_boost_control;
  char status[UHF_DETAIL_BYTES];
} uhf_power_guard_t;

esp_err_t uhf_service_start(void);
void uhf_service_stop(void);
bool uhf_service_running(void);
esp_err_t uhf_service_get(uhf_snapshot_t *out_snapshot);
esp_err_t uhf_service_pause(bool paused);
esp_err_t uhf_service_clear(void);
esp_err_t uhf_service_power_get(uhf_power_config_t *out_config);
esp_err_t uhf_service_power_set(uint16_t current_ma, bool save);
/* One start only, RAM only. Cancelling and arming require an idle service. */
esp_err_t uhf_service_bench_arm(bool arm);
esp_err_t uhf_service_bench_arm_current(uint16_t current_ma);
/* One 1400 mA / 10 s session without USB host, data routing or reader commands. */
esp_err_t uhf_service_power_only_arm(bool arm);
esp_err_t uhf_service_guard_get(uhf_power_guard_t *out_guard);
const char *uhf_service_guard_reason_name(uhf_guard_reason_t reason);
#ifdef __cplusplus
}
#endif
#endif
