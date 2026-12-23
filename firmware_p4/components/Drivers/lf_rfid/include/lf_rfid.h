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

/**
 * @file lf_rfid.h
 * @brief Native High Boy V2 125 kHz RFID antenna/demodulator driver.
 *
 * GPIO2 drives the push-pull carrier stage; GPIO11 drives load modulation.
 * GPIO15 is carrier feedback and GPIO16 is demodulated data. See docs/rfid
 * for schematic evidence and the electrical checks still required on hardware.
 * LF and NFC use separate coils and remain interlocked by rf_frontend.
 */

#ifndef LF_RFID_H
#define LF_RFID_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define LF_RFID_TIMER_SOURCE_HZ         80000000U
#define LF_RFID_TIMER_PERIOD_TICKS      256U
#define LF_RFID_TIMER_TOLERANCE_DIVISOR 1000U
#define LF_RFID_DUTY_SCALE              1000U
#define LF_RFID_NOMINAL_HZ              125000U
#define LF_RFID_MIN_HZ                  62500U
#define LF_RFID_MAX_HZ                  140000U
#define LF_RFID_DEFAULT_DUTY_PERMILLE   500U
#define LF_RFID_MIN_DUTY_PERMILLE       100U
#define LF_RFID_MAX_DUTY_PERMILLE       900U
#define LF_RFID_DETECT_MIN_HZ           80000U
#define LF_RFID_DETECT_MAX_HZ           200000U
#define LF_RFID_MEASURE_MIN_MS          10U
#define LF_RFID_MEASURE_MAX_MS          1000U
// The P4 LEDC divider is 18-bit Q8. With a 256-tick period, 305 Hz overflows it.
#define LF_RFID_MOD_RATE_MIN_HZ     306U
#define LF_RFID_MOD_RATE_MAX_HZ     10000U
#define LF_RFID_MOD_DURATION_MIN_MS 20U
#define LF_RFID_MOD_DURATION_MAX_MS 2000U
#define LF_RFID_RAW_MAX_EDGES       512U
#define LF_RFID_SAMPLE_PERIOD_US    64U
#define LF_RFID_SAMPLE_CAPACITY     4096U
#define LF_RFID_SAMPLE_MIN_MS       40U
#define LF_RFID_SAMPLE_MAX_MS       1000U

typedef struct {
  uint32_t delta_us;
  uint8_t level;
} lf_rfid_edge_t;

typedef struct {
  uint32_t requested_hz;
  uint32_t generated_hz;
  uint32_t measured_hz;
  int32_t frequency_error_ppm;
  uint32_t period_min_ns;
  uint32_t period_max_ns;
  uint32_t period_jitter_ppm;
  uint16_t carrier_duty_permille; // Quantized LEDC register setting, zero on passive input.
  uint32_t carrier_edges;
  uint32_t data_edges;
  uint32_t data_edge_rate_hz;
  uint32_t window_ms;
  uint8_t quality_percent;
  bool carrier_present;
  bool field_active;
} lf_rfid_field_report_t;

// A diagnostic sampled a high level while both controls were expected to be low.
#define LF_RFID_ERR_OUTPUT_HIGH ESP_ERR_NOT_ALLOWED

typedef struct {
  bool is_coil_high;
  bool is_load_high;
} lf_rfid_idle_levels_t;

typedef struct {
  bool is_carrier_high;
  bool is_data_high;
} lf_rfid_feedback_levels_t;

typedef struct {
  bool gpio_static_ok;
  bool carrier_present;
  bool frequency_ok;
  bool is_idle_high;
  lf_rfid_field_report_t field;
} lf_rfid_self_test_t;

static inline bool lf_rfid_in_drive_band(uint32_t hz) {
  return hz >= LF_RFID_MIN_HZ && hz <= LF_RFID_MAX_HZ;
}

static inline bool lf_rfid_drive_valid(uint32_t hz, uint16_t duty_permille) {
  return lf_rfid_in_drive_band(hz) && duty_permille >= LF_RFID_MIN_DUTY_PERMILLE &&
         duty_permille <= LF_RFID_MAX_DUTY_PERMILLE;
}

// The P4 divider rounds within 0.1% across the supported carrier range.
static inline bool lf_rfid_timer_frequency_matches(uint32_t requested_hz, uint32_t timer_hz) {
  if (!requested_hz || !timer_hz)
    return false;
  uint32_t delta = timer_hz > requested_hz ? timer_hz - requested_hz : requested_hz - timer_hz;
  return delta <= 1U + (requested_hz - 1U) / LF_RFID_TIMER_TOLERANCE_DIVISOR;
}

static inline uint16_t lf_rfid_timer_high_ticks(uint16_t duty_permille) {
  return (uint16_t)((LF_RFID_TIMER_PERIOD_TICKS * duty_permille + LF_RFID_DUTY_SCALE / 2U) /
                    LF_RFID_DUTY_SCALE);
}

static inline uint16_t lf_rfid_timer_duty_permille(uint16_t high_ticks) {
  return (uint16_t)((high_ticks * LF_RFID_DUTY_SCALE + LF_RFID_TIMER_PERIOD_TICKS / 2U) /
                    LF_RFID_TIMER_PERIOD_TICKS);
}

// Passive detection has a separate band from active drive and loopback.
static inline bool lf_rfid_external_field_present(uint32_t measured_hz) {
  return measured_hz >= LF_RFID_DETECT_MIN_HZ && measured_hz <= LF_RFID_DETECT_MAX_HZ;
}

// Final power-off prevents any further initialization until reboot.
esp_err_t lf_rfid_init(void);
void lf_rfid_deinit(void);

// The two levels are valid on ESP_OK or LF_RFID_ERR_OUTPUT_HIGH. Never enables a drive.
esp_err_t lf_rfid_check_idle_outputs(lf_rfid_idle_levels_t *out_levels);
// Instantaneous CL/DA for status only. Does not start a counter or a field.
// ESP_ERR_NOT_FINISHED means a previous stop or initial output reset needs a retry.
esp_err_t lf_rfid_get_feedback_levels(lf_rfid_feedback_levels_t *out_levels);

esp_err_t lf_rfid_field_start(uint32_t frequency_hz, uint16_t duty_permille);
// The exclusive owner may gate LEDC between measurement windows without releasing LF.
// Check stop on error, cancellation or exit, including while paused.
esp_err_t lf_rfid_field_pause(void);
esp_err_t lf_rfid_field_resume(uint32_t frequency_hz, uint16_t duty_permille);
bool lf_rfid_field_is_paused(void);
// A concurrent driver operation or foreign reservation returns ESP_ERR_INVALID_STATE.
// A caller without a task reservation checks both pads, even after failed init.
// After a manual drive, a failed low check retains ownership for retry.
// At final power-off the power task rechecks the pads after worker cleanup.
esp_err_t lf_rfid_field_stop_checked(void);
void lf_rfid_field_stop(void);
bool lf_rfid_field_is_on(void);
// Last verified LEDC carrier setting. Zero means unavailable or invalid.
uint32_t lf_rfid_field_frequency(void);

/** Measure digital feedback while the field is on. An interrupted window
 * returns no partial result. The owner must still perform a checked stop.
 */
esp_err_t lf_rfid_measure(uint32_t window_ms, lf_rfid_field_report_t *out);

/**
 * Listen for an externally generated LF field with both LF output MOSFET
 * controls checked low before and after the window. A failed check discards
 * the report. Use lf_rfid_external_field_present(report.measured_hz)
 * for passive detection. The legacy carrier_present flag uses the drive band.
 * On failure retry checked stop before releasing ownership.
 */
esp_err_t lf_rfid_listen_external(uint32_t window_ms, lf_rfid_field_report_t *out);

/**
 * Briefly toggle the GPIO11/T2 load path while an external 125 kHz field is
 * present. The driver checks timer feedback and restores the carrier route.
 * ESP_OK only confirms the command path. The coil drive remains off.
 * A final shutdown request interrupts the wait and requires checked cleanup.
 */
esp_err_t lf_rfid_modulation_test(uint32_t rate_hz,
                                  uint32_t duration_ms,
                                  lf_rfid_field_report_t *external_field);

/** Capture transition intervals from 125KHz_DA while the LF field is active. */
esp_err_t lf_rfid_capture_edges(uint32_t duration_ms,
                                lf_rfid_edge_t *edges,
                                size_t capacity,
                                size_t *out_count);

/** Capture bounded GPIO levels into caller-owned storage while the field is active. */
esp_err_t
lf_rfid_sample_read(uint32_t timeout_ms, uint8_t *samples, size_t capacity, size_t *out_count);

/** Short bring-up test. Success requires checked shutdown. A failed shutdown
 * retains ownership until lf_rfid_field_stop_checked() succeeds.
 */
esp_err_t lf_rfid_self_test(lf_rfid_self_test_t *out);

#ifdef __cplusplus
}
#endif

#endif // LF_RFID_H
