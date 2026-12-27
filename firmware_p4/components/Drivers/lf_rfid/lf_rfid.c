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

#include "lf_rfid.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lf_rfid_output.h"
#include "pin_def.h"
#include "rf_frontend.h"

static const char *TAG = "LF_RFID";

#define LF_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define LF_LEDC_TIMER      LEDC_TIMER_3
#define LF_LEDC_CHANNEL    LEDC_CHANNEL_7
#define LF_LEDC_RESOLUTION LEDC_TIMER_8_BIT
#define LF_US_PER_MS       1000U
#define LF_US_PER_SECOND   1000000ULL
#define LF_SETTLE_MS       5U
#define LF_PCNT_CHUNK_MS   100U
#define LF_LOAD_CHECK_MS   100U
#define LF_PCNT_GLITCH_NS  250U
#define LF_PCNT_HIGH_LIMIT 30000

_Static_assert(LF_RFID_TIMER_PERIOD_TICKS == (1U << LF_LEDC_RESOLUTION),
               "LF timer preview must use the configured LEDC resolution");
_Static_assert(LF_RFID_DETECT_MAX_HZ *LF_PCNT_CHUNK_MS < LF_PCNT_HIGH_LIMIT * LF_US_PER_MS,
               "A passive measurement chunk must fit in PCNT");
#define LF_EXTERNAL_CHECK_MS 30U
#define LF_SELF_TEST_MS      20U
#define LF_SELF_TEST_MAX_PPM 50000

typedef struct {
  volatile uint32_t data_edges;
  volatile int64_t last_data_edge_us;
  lf_rfid_edge_t *volatile capture;
  volatile size_t capture_capacity;
  volatile size_t capture_count;
} lf_capture_state_t;

static atomic_bool s_initialized;
static bool s_has_data_isr;
static bool s_reset_pending;
static atomic_bool s_field_on;
static atomic_bool s_is_paused;
static bool s_has_passive_claim;
static bool s_restore_load_route;
static bool s_counter_enabled;
static bool s_counter_running;
static bool s_needs_stop;
static uint16_t s_requested_duty;
static uint32_t s_requested_hz = LF_RFID_NOMINAL_HZ;
static _Atomic uint32_t s_generated_hz;
static atomic_flag s_control_busy = ATOMIC_FLAG_INIT;
static portMUX_TYPE s_data_lock = portMUX_INITIALIZER_UNLOCKED;
static lf_capture_state_t s_capture;
static bool s_is_data_armed;
static pcnt_unit_handle_t s_carrier_counter;
static pcnt_channel_handle_t s_carrier_channel;

static esp_err_t release_init_resources(void);
static esp_err_t stop_field(void);

static esp_err_t finish_control(esp_err_t result) {
  atomic_flag_clear_explicit(&s_control_busy, memory_order_release);
  return result;
}

// Manual controls have no persistent task reservation. Serialize them with power-off.
static bool begin_control(void) {
  if (!rf_frontend_can_access(RF_FRONTEND_LF_125KHZ))
    return false;
  if (atomic_flag_test_and_set_explicit(&s_control_busy, memory_order_acquire))
    return false;
  // A new reservation can intervene between the initial check and acquisition.
  if (rf_frontend_can_access(RF_FRONTEND_LF_125KHZ))
    return true;
  (void)finish_control(ESP_ERR_INVALID_STATE);
  return false;
}

static void reset_measurement_state(void) {
  portENTER_CRITICAL(&s_data_lock);
  s_is_data_armed = false;
  memset(&s_capture, 0, sizeof(s_capture));
  portEXIT_CRITICAL(&s_data_lock);
}

static void IRAM_ATTR data_isr(void *arg) {
  (void)arg;
  portENTER_CRITICAL_ISR(&s_data_lock);
  if (s_is_data_armed) {
    const int64_t now = esp_timer_get_time();
    s_capture.data_edges++;

    if (s_capture.capture != NULL && s_capture.capture_count < s_capture.capture_capacity &&
        s_capture.last_data_edge_us != 0) {
      const size_t index = s_capture.capture_count++;
      s_capture.capture[index].delta_us = (uint32_t)(now - s_capture.last_data_edge_us);
      s_capture.capture[index].level = (uint8_t)gpio_get_level(GPIO_RFID_LF_DATA_PIN);
    }
    s_capture.last_data_edge_us = now;
  }
  portEXIT_CRITICAL_ISR(&s_data_lock);
}

static esp_err_t set_measurement_interrupts(bool enable_data) {
  // Close the window before the SDK calls, including when disabling a pin will fail.
  if (!enable_data) {
    portENTER_CRITICAL(&s_data_lock);
    s_is_data_armed = false;
    s_capture.capture = NULL;
    s_capture.capture_capacity = 0;
    portEXIT_CRITICAL(&s_data_lock);
  }

  esp_err_t error = gpio_intr_disable(GPIO_RFID_LF_CARRIER_PIN);
  if (!enable_data) {
    esp_err_t data_error = gpio_intr_disable(GPIO_RFID_LF_DATA_PIN);
    return error == ESP_OK ? data_error : error;
  }
  if (error == ESP_OK)
    error = gpio_set_intr_type(GPIO_RFID_LF_DATA_PIN, GPIO_INTR_ANYEDGE);
  if (error == ESP_OK)
    error = gpio_intr_enable(GPIO_RFID_LF_DATA_PIN);
  if (error == ESP_OK) {
    portENTER_CRITICAL(&s_data_lock);
    s_is_data_armed = true;
    portEXIT_CRITICAL(&s_data_lock);
  }
  return error;
}

static esp_err_t lower_outputs(void) {
  esp_err_t coil = gpio_set_level(GPIO_RFID_LF_COIL_PIN, 0);
  esp_err_t load = gpio_set_level(GPIO_RFID_LF_MOD_PIN, 0);
  return coil == ESP_OK ? load : coil;
}

static esp_err_t configure_idle_outputs(void) {
  // Preload both latches before connecting either pad to a GPIO output.
  gpio_config_t output_cfg = {
      .pin_bit_mask = (1ULL << GPIO_RFID_LF_COIL_PIN) | (1ULL << GPIO_RFID_LF_MOD_PIN),
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_ENABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  s_reset_pending = true;
  esp_err_t error = lower_outputs();
  if (error == ESP_OK)
    error = gpio_config(&output_cfg);
  if (error == ESP_OK)
    s_reset_pending = false;
  return error;
}

static esp_err_t sample_idle_outputs(lf_rfid_idle_levels_t *out_levels) {
  // Output-only pads read as zero. Enabling the input preserves the peripheral route.
  esp_err_t error = gpio_input_enable(GPIO_RFID_LF_COIL_PIN);
  if (error == ESP_OK)
    error = gpio_input_enable(GPIO_RFID_LF_MOD_PIN);
  if (error != ESP_OK)
    return error;
  out_levels->is_coil_high = gpio_get_level(GPIO_RFID_LF_COIL_PIN) != 0;
  out_levels->is_load_high = gpio_get_level(GPIO_RFID_LF_MOD_PIN) != 0;
  return out_levels->is_coil_high || out_levels->is_load_high ? LF_RFID_ERR_OUTPUT_HIGH : ESP_OK;
}

static esp_err_t read_timer_frequency(uint32_t requested_hz, uint32_t *out_hz) {
  *out_hz = 0;
  uint32_t actual = ledc_get_freq(LF_LEDC_MODE, LF_LEDC_TIMER);
  if (!actual)
    return ESP_FAIL;
  if (!lf_rfid_timer_frequency_matches(requested_hz, actual))
    return ESP_ERR_INVALID_RESPONSE;
  *out_hz = actual;
  return ESP_OK;
}

static esp_err_t check_nominal_timer(void) {
  uint32_t actual;
  esp_err_t error = read_timer_frequency(LF_RFID_NOMINAL_HZ, &actual);
  s_generated_hz = actual;
  if (error == ESP_OK)
    s_requested_hz = LF_RFID_NOMINAL_HZ;
  return error;
}

esp_err_t lf_rfid_init(void) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (rf_frontend_is_lf_shutting_down())
    return finish_control(ESP_ERR_INVALID_STATE);
  if (s_initialized)
    return finish_control(ESP_OK);

  esp_err_t err = release_init_resources();
  if (err != ESP_OK)
    return finish_control(err);

  err = configure_idle_outputs();
  if (err != ESP_OK)
    goto cleanup;

  gpio_config_t input_cfg = {
      .pin_bit_mask = (1ULL << GPIO_RFID_LF_CARRIER_PIN) | (1ULL << GPIO_RFID_LF_DATA_PIN),
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  err = gpio_config(&input_cfg);
  if (err != ESP_OK)
    goto cleanup;

  pcnt_unit_config_t counter_cfg = {
      .low_limit = -1,
      .high_limit = LF_PCNT_HIGH_LIMIT,
      .flags.accum_count = true,
  };
  err = pcnt_new_unit(&counter_cfg, &s_carrier_counter);
  if (err != ESP_OK)
    goto cleanup;
  // A long scheduling delay or an out-of-band signal can cross the hardware limit.
  err = pcnt_unit_add_watch_point(s_carrier_counter, LF_PCNT_HIGH_LIMIT);
  if (err != ESP_OK)
    goto cleanup;
  pcnt_glitch_filter_config_t filter_cfg = {
      .max_glitch_ns = LF_PCNT_GLITCH_NS,
  };
  err = pcnt_unit_set_glitch_filter(s_carrier_counter, &filter_cfg);
  if (err != ESP_OK)
    goto cleanup;
  pcnt_chan_config_t counter_channel_cfg = {
      .edge_gpio_num = GPIO_RFID_LF_CARRIER_PIN,
      .level_gpio_num = -1,
  };
  err = pcnt_new_channel(s_carrier_counter, &counter_channel_cfg, &s_carrier_channel);
  if (err != ESP_OK)
    goto cleanup;
  err = pcnt_channel_set_edge_action(
      s_carrier_channel, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_HOLD);
  if (err != ESP_OK)
    goto cleanup;
  err = pcnt_channel_set_level_action(
      s_carrier_channel, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_KEEP);
  if (err != ESP_OK)
    goto cleanup;

  ledc_timer_config_t timer = {
      .speed_mode = LF_LEDC_MODE,
      .duty_resolution = LF_LEDC_RESOLUTION,
      .timer_num = LF_LEDC_TIMER,
      .freq_hz = LF_RFID_NOMINAL_HZ,
      /* ESP32-P4 has one global LEDC clock for all low-speed timers. Use the
       * 80 MHz PLL source also selected by the 5 kHz/13-bit display backlight,
       * otherwise AUTO picks XTAL here and the display timer cannot start. */
      .clk_cfg = LEDC_USE_PLL_DIV_CLK,
  };
  err = ledc_timer_config(&timer);
  if (err != ESP_OK)
    goto cleanup;

  ledc_channel_config_t channel = {
      .gpio_num = GPIO_RFID_LF_COIL_PIN,
      .speed_mode = LF_LEDC_MODE,
      .channel = LF_LEDC_CHANNEL,
      .intr_type = LEDC_INTR_DISABLE,
      .timer_sel = LF_LEDC_TIMER,
      .duty = 0,
      .hpoint = 0,
      .flags.output_invert = 0,
  };
  err = ledc_channel_config(&channel);
  if (err != ESP_OK)
    goto cleanup;

  err = gpio_isr_handler_add(GPIO_RFID_LF_DATA_PIN, data_isr, NULL);
  if (err != ESP_OK) {
    goto cleanup;
  }
  s_has_data_isr = true;
  err = set_measurement_interrupts(false);
  if (err != ESP_OK)
    goto cleanup;

  err = check_nominal_timer();
  if (err != ESP_OK)
    goto cleanup;
  s_initialized = true;
  ESP_LOGI(TAG,
           "Ready: CARRIER_OUT=GPIO%d LOAD=GPIO%d CL=GPIO%d DA=GPIO%d (field OFF)",
           GPIO_RFID_LF_COIL_PIN,
           GPIO_RFID_LF_MOD_PIN,
           GPIO_RFID_LF_CARRIER_PIN,
           GPIO_RFID_LF_DATA_PIN);
  return finish_control(ESP_OK);
cleanup:
  ESP_LOGE(TAG, "Initialization failed: %s", esp_err_to_name(err));
  if (release_init_resources() != ESP_OK)
    ESP_LOGE(TAG, "Initialization cleanup retained");
  return finish_control(err);
}

void lf_rfid_deinit(void) {
  if (!begin_control())
    return;
  esp_err_t error = stop_field();
  if (error == ESP_OK) {
    s_initialized = false;
    error = release_init_resources();
  }
  (void)finish_control(error);
}

static esp_err_t release_init_resources(void) {
  esp_err_t error;
  if (s_reset_pending) {
    error = configure_idle_outputs();
    if (error != ESP_OK)
      return error;
  }
  if (s_has_data_isr) {
    error = gpio_isr_handler_remove(GPIO_RFID_LF_DATA_PIN);
    if (error != ESP_OK)
      return error;
    s_has_data_isr = false;
  }
  if (s_carrier_channel != NULL) {
    error = pcnt_del_channel(s_carrier_channel);
    if (error != ESP_OK)
      return error;
    s_carrier_channel = NULL;
  }
  if (s_carrier_counter != NULL) {
    error = pcnt_del_unit(s_carrier_counter);
    if (error != ESP_OK)
      return error;
    s_carrier_counter = NULL;
  }
  return ESP_OK;
}

static esp_err_t finish_measurement(void) {
  esp_err_t error = set_measurement_interrupts(false);
  if (s_counter_running) {
    esp_err_t stop = pcnt_unit_stop(s_carrier_counter);
    if (stop != ESP_OK)
      return stop;
    s_counter_running = false;
  }
  if (s_counter_enabled) {
    esp_err_t disable = pcnt_unit_disable(s_carrier_counter);
    if (disable != ESP_OK)
      return disable;
    s_counter_enabled = false;
  }
  return error;
}

static esp_err_t quiet_outputs(void) {
  esp_err_t pwm = ledc_stop(LF_LEDC_MODE, LF_LEDC_CHANNEL, 0);
  esp_err_t pins = lower_outputs();
  return pwm == ESP_OK ? pins : pwm;
}

esp_err_t lf_rfid_check_idle_outputs(lf_rfid_idle_levels_t *out_levels) {
  if (!out_levels)
    return ESP_ERR_INVALID_ARG;
  *out_levels = (lf_rfid_idle_levels_t){0};
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!s_initialized || s_needs_stop || s_field_on || s_is_paused || s_has_passive_claim ||
      rf_frontend_get_mode() != RF_FRONTEND_IDLE) {
    return finish_control(ESP_ERR_INVALID_STATE);
  }
  esp_err_t error = rf_frontend_claim(RF_FRONTEND_LF_125KHZ);
  if (error == ESP_OK) {
    error = sample_idle_outputs(out_levels);
    rf_frontend_release(RF_FRONTEND_LF_125KHZ);
  }
  return finish_control(error);
}

esp_err_t lf_rfid_get_feedback_levels(lf_rfid_feedback_levels_t *out_levels) {
  if (!out_levels)
    return ESP_ERR_INVALID_ARG;
  *out_levels = (lf_rfid_feedback_levels_t){0};
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (s_needs_stop || s_reset_pending)
    return finish_control(ESP_ERR_NOT_FINISHED);
  if (!s_initialized)
    return finish_control(ESP_ERR_INVALID_STATE);
  out_levels->is_carrier_high = gpio_get_level(GPIO_RFID_LF_CARRIER_PIN) != 0;
  out_levels->is_data_high = gpio_get_level(GPIO_RFID_LF_DATA_PIN) != 0;
  return finish_control(ESP_OK);
}

static esp_err_t enable_carrier(uint32_t frequency_hz, uint16_t duty_permille) {
  // A previously low control can change during a pause.
  lf_rfid_idle_levels_t levels;
  esp_err_t error = sample_idle_outputs(&levels);
  if (error != ESP_OK)
    return error;
  bool is_retained = s_is_paused && frequency_hz == s_requested_hz;
  if (!is_retained) {
    s_generated_hz = 0;
    error = ledc_set_freq(LF_LEDC_MODE, LF_LEDC_TIMER, frequency_hz);
    if (error != ESP_OK)
      return error;
  }
  uint32_t actual;
  error = read_timer_frequency(frequency_hz, &actual);
  if (error != ESP_OK || (is_retained && actual != s_generated_hz)) {
    s_generated_hz = 0;
    return error == ESP_OK ? ESP_ERR_INVALID_RESPONSE : error;
  }

  if (!s_is_paused) {
    error = gpio_set_level(GPIO_RFID_LF_MOD_PIN, 0);
    if (error == ESP_OK)
      error = ledc_set_pin(GPIO_RFID_LF_COIL_PIN, LF_LEDC_MODE, LF_LEDC_CHANNEL);
  }
  if (error == ESP_OK && (!s_is_paused || duty_permille != s_requested_duty)) {
    error = ledc_set_duty(LF_LEDC_MODE, LF_LEDC_CHANNEL, lf_rfid_timer_high_ticks(duty_permille));
  }
  if (error != ESP_OK)
    return error;

  // Shutdown may have started after the claim or during a pause.
  if (rf_frontend_is_lf_shutting_down())
    return ESP_ERR_INVALID_STATE;
  // An update can reach the output even when its acknowledgement fails.
  s_is_paused = false;
  s_field_on = true;
  error = ledc_update_duty(LF_LEDC_MODE, LF_LEDC_CHANNEL);
  if (error == ESP_OK) {
    s_requested_hz = frequency_hz;
    s_requested_duty = duty_permille;
    s_generated_hz = actual;
  }
  return error;
}

esp_err_t lf_rfid_field_start(uint32_t frequency_hz, uint16_t duty_permille) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!s_initialized || s_has_passive_claim || s_is_paused || s_needs_stop) {
    return finish_control(ESP_ERR_INVALID_STATE);
  }
  if (!lf_rfid_drive_valid(frequency_hz, duty_permille))
    return finish_control(ESP_ERR_INVALID_ARG);
  if (s_field_on) {
    if (rf_frontend_is_lf_shutting_down())
      return finish_control(ESP_ERR_INVALID_STATE);
    bool matches = frequency_hz == s_requested_hz && duty_permille == s_requested_duty;
    return finish_control(matches ? ESP_OK : ESP_ERR_INVALID_STATE);
  }

  esp_err_t error = rf_frontend_claim(RF_FRONTEND_LF_125KHZ);
  if (error != ESP_OK)
    return finish_control(error);
  error = enable_carrier(frequency_hz, duty_permille);
  if (error != ESP_OK) {
    if (s_field_on)
      (void)stop_field();
    else
      rf_frontend_release(RF_FRONTEND_LF_125KHZ);
  }
  return finish_control(error);
}

static bool can_gate_carrier(void) {
  return rf_frontend_owns_reservation(RF_FRONTEND_LF_125KHZ) &&
         rf_frontend_get_mode() == RF_FRONTEND_LF_125KHZ && s_initialized && !s_needs_stop &&
         !s_has_passive_claim && !s_counter_enabled && !s_counter_running;
}

esp_err_t lf_rfid_field_pause(void) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!can_gate_carrier() || !s_field_on)
    return finish_control(ESP_ERR_INVALID_STATE);
  // LEDC idle-low gates the channel without resetting the timer or its route.
  esp_err_t error = quiet_outputs();
  lf_rfid_idle_levels_t levels;
  if (error == ESP_OK)
    error = sample_idle_outputs(&levels);
  if (error != ESP_OK) {
    s_needs_stop = true;
    return finish_control(error);
  }
  s_field_on = false;
  s_is_paused = true;
  return finish_control(ESP_OK);
}

esp_err_t lf_rfid_field_resume(uint32_t frequency_hz, uint16_t duty_permille) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!can_gate_carrier() || !s_is_paused)
    return finish_control(ESP_ERR_INVALID_STATE);
  if (!lf_rfid_drive_valid(frequency_hz, duty_permille))
    return finish_control(ESP_ERR_INVALID_ARG);
  esp_err_t error = enable_carrier(frequency_hz, duty_permille);
  if (error != ESP_OK)
    (void)stop_field();
  return finish_control(error);
}

bool lf_rfid_field_is_paused(void) {
  return s_is_paused;
}

esp_err_t lf_rfid_field_stop_checked(void) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  return finish_control(stop_field());
}

static esp_err_t confirm_stopped_outputs(void) {
  // At power-off the unreserved caller checks again after the worker has exited.
  if (rf_frontend_owns_reservation(RF_FRONTEND_LF_125KHZ))
    return ESP_OK;
  lf_rfid_idle_levels_t levels;
  return sample_idle_outputs(&levels);
}

static esp_err_t stop_field(void) {
  if (!s_initialized) {
    esp_err_t cleanup = release_init_resources();
    return cleanup == ESP_OK ? confirm_stopped_outputs() : cleanup;
  }
  bool was_driving = s_field_on || s_is_paused || s_restore_load_route || s_needs_stop;
  esp_err_t measurement = finish_measurement();
  esp_err_t outputs = quiet_outputs();
  if (outputs == ESP_OK && s_restore_load_route) {
    // Route LEDC back only after its stop and both low outputs were acknowledged.
    outputs = lf_rfid_output_restore_low(GPIO_RFID_LF_MOD_PIN);
    if (outputs == ESP_OK)
      outputs = ledc_set_pin(GPIO_RFID_LF_COIL_PIN, LF_LEDC_MODE, LF_LEDC_CHANNEL);
    if (outputs == ESP_OK)
      outputs = ledc_set_freq(LF_LEDC_MODE, LF_LEDC_TIMER, LF_RFID_NOMINAL_HZ);
    if (outputs == ESP_OK)
      outputs = check_nominal_timer();
    if (outputs == ESP_OK)
      s_restore_load_route = false;
  }
  s_needs_stop = measurement != ESP_OK || outputs != ESP_OK;
  if (s_needs_stop)
    return measurement != ESP_OK ? measurement : outputs;

  bool require_low = was_driving || rf_frontend_is_lf_shutting_down();
  if (require_low || !s_has_passive_claim) {
    outputs = confirm_stopped_outputs();
    if (outputs != ESP_OK) {
      // An idle observation alone must not create an owner or retain a passive claim.
      s_needs_stop = require_low;
      return outputs;
    }
  }
  bool release = s_field_on || s_is_paused || s_has_passive_claim;
  s_field_on = false;
  s_is_paused = false;
  s_has_passive_claim = false;
  if (release)
    rf_frontend_release(RF_FRONTEND_LF_125KHZ);
  return ESP_OK;
}

void lf_rfid_field_stop(void) {
  esp_err_t error = lf_rfid_field_stop_checked();
  if (error != ESP_OK)
    ESP_LOGE(TAG, "LF stop not confirmed: %s", esp_err_to_name(error));
}

bool lf_rfid_field_is_on(void) {
  return s_field_on;
}

uint32_t lf_rfid_field_frequency(void) {
  return s_initialized ? s_generated_hz : 0;
}

static esp_err_t measure_feedback(uint32_t window_ms,
                                  uint32_t reference_hz,
                                  uint32_t generated_hz,
                                  bool field_active,
                                  lf_rfid_field_report_t *out) {
  if (out == NULL || window_ms < LF_RFID_MEASURE_MIN_MS || window_ms > LF_RFID_MEASURE_MAX_MS) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(out, 0, sizeof(*out));
  if (!s_initialized || s_needs_stop || s_counter_enabled || rf_frontend_is_lf_shutting_down()) {
    return ESP_ERR_INVALID_STATE;
  }

  reset_measurement_state();
  esp_err_t err = set_measurement_interrupts(true);
  if (err == ESP_OK) {
    err = pcnt_unit_enable(s_carrier_counter);
    s_counter_enabled = err == ESP_OK;
  }
  uint32_t remaining_ms = window_ms;
  uint64_t elapsed_us = 0;
  uint64_t carrier_pulses = 0;
  while (err == ESP_OK && remaining_ms > 0) {
    if (rf_frontend_is_lf_shutting_down()) {
      err = ESP_ERR_INVALID_STATE;
      break;
    }
    const uint32_t chunk_ms = remaining_ms > LF_PCNT_CHUNK_MS ? LF_PCNT_CHUNK_MS : remaining_ms;
    err = pcnt_unit_clear_count(s_carrier_counter);
    if (err != ESP_OK) {
      break;
    }
    const int64_t started_us = esp_timer_get_time();
    err = pcnt_unit_start(s_carrier_counter);
    if (err != ESP_OK) {
      break;
    }
    s_counter_running = true;
    vTaskDelay(pdMS_TO_TICKS(chunk_ms));
    err = pcnt_unit_stop(s_carrier_counter);
    if (err != ESP_OK)
      break;
    s_counter_running = false;
    const int64_t stopped_us = esp_timer_get_time();
    int chunk_pulses = 0;
    err = pcnt_unit_get_count(s_carrier_counter, &chunk_pulses);
    if (err != ESP_OK) {
      break;
    }
    if (chunk_pulses < 0 || stopped_us <= started_us) {
      err = ESP_ERR_INVALID_RESPONSE;
      break;
    }
    carrier_pulses += (uint32_t)chunk_pulses;
    elapsed_us += (uint64_t)(stopped_us - started_us);
    remaining_ms -= chunk_ms;
  }
  esp_err_t cleanup = finish_measurement();
  if (cleanup != ESP_OK) {
    s_needs_stop = true;
    ESP_LOGE(TAG, "LF measurement cleanup retained: %s", esp_err_to_name(cleanup));
    return cleanup;
  }
  if (err != ESP_OK)
    return err;

  out->requested_hz = reference_hz;
  out->generated_hz = generated_hz;
  out->window_ms = window_ms;
  out->carrier_edges = (uint32_t)carrier_pulses;
  out->data_edges = s_capture.data_edges;
  out->data_edge_rate_hz = (uint32_t)((out->data_edges * LF_US_PER_SECOND) / elapsed_us);
  out->field_active = field_active;

  if (carrier_pulses >= 2) {
    out->measured_hz = (uint32_t)((carrier_pulses * LF_US_PER_SECOND) / elapsed_us);
    out->carrier_present = lf_rfid_in_drive_band(out->measured_hz);
    out->frequency_error_ppm = (int32_t)(((int64_t)out->measured_hz - (int64_t)reference_hz) *
                                         1000000LL / (int64_t)reference_hz);

    int quality = 100;
    int64_t abs_error = out->frequency_error_ppm;
    if (abs_error < 0) {
      abs_error = -abs_error;
    }
    quality -= (int)((abs_error / 1000) > 45 ? 45 : (abs_error / 1000));
    if (quality < 0) {
      quality = 0;
    }
    out->quality_percent = (uint8_t)quality;
  }
  return ESP_OK;
}

esp_err_t lf_rfid_measure(uint32_t window_ms, lf_rfid_field_report_t *out) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!s_initialized || !s_field_on)
    return finish_control(ESP_ERR_INVALID_STATE);
  esp_err_t error = measure_feedback(window_ms, s_requested_hz, s_generated_hz, true, out);
  if (error != ESP_OK)
    return finish_control(error);
  // PCNT observes CL frequency. Only the LEDC register tells us the configured high time.
  uint32_t ticks = ledc_get_duty(LF_LEDC_MODE, LF_LEDC_CHANNEL);
  if (ticks != lf_rfid_timer_high_ticks(s_requested_duty) ||
      ledc_get_freq(LF_LEDC_MODE, LF_LEDC_TIMER) != s_generated_hz) {
    *out = (lf_rfid_field_report_t){0};
    s_generated_hz = 0;
    s_needs_stop = true;
    return finish_control(ESP_ERR_INVALID_RESPONSE);
  }
  out->carrier_duty_permille = lf_rfid_timer_duty_permille((uint16_t)ticks);
  return finish_control(ESP_OK);
}

static esp_err_t measure_passive(uint32_t window_ms, lf_rfid_field_report_t *out) {
  lf_rfid_idle_levels_t levels;
  esp_err_t error = quiet_outputs();
  if (error == ESP_OK)
    error = sample_idle_outputs(&levels);
  if (error == ESP_OK) {
    error = measure_feedback(window_ms, LF_RFID_NOMINAL_HZ, 0, false, out);
  }
  // A control may have gone high while the counter was running.
  if (error == ESP_OK)
    error = sample_idle_outputs(&levels);
  if (error != ESP_OK)
    *out = (lf_rfid_field_report_t){0};
  return error;
}

esp_err_t lf_rfid_listen_external(uint32_t window_ms, lf_rfid_field_report_t *out) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (out == NULL || window_ms < LF_RFID_MEASURE_MIN_MS || window_ms > LF_RFID_MEASURE_MAX_MS) {
    return finish_control(ESP_ERR_INVALID_ARG);
  }
  memset(out, 0, sizeof(*out));
  if (!s_initialized || s_field_on || s_is_paused || s_needs_stop || s_has_passive_claim ||
      rf_frontend_get_mode() != RF_FRONTEND_IDLE) {
    return finish_control(ESP_ERR_INVALID_STATE);
  }

  esp_err_t error = rf_frontend_claim(RF_FRONTEND_LF_125KHZ);
  if (error != ESP_OK)
    return finish_control(error);
  s_has_passive_claim = true;
  error = measure_passive(window_ms, out);
  if (error != ESP_OK) {
    esp_err_t cleanup = stop_field();
    return finish_control(cleanup == ESP_OK ? error : cleanup);
  }
  s_has_passive_claim = false;
  rf_frontend_release(RF_FRONTEND_LF_125KHZ);
  return finish_control(ESP_OK);
}

static esp_err_t wait_load_test(uint32_t duration_ms) {
  int64_t deadline = esp_timer_get_time() + (int64_t)duration_ms * LF_US_PER_MS;
  uint32_t remaining_ms = duration_ms;
  while (remaining_ms && !rf_frontend_is_lf_shutting_down()) {
    uint32_t step_ms = remaining_ms > LF_LOAD_CHECK_MS ? LF_LOAD_CHECK_MS : remaining_ms;
    vTaskDelay(pdMS_TO_TICKS(step_ms));
    remaining_ms -= step_ms;
    // A late wake must not extend the next wait past the original deadline.
    int64_t budget_us = deadline - esp_timer_get_time();
    if (budget_us <= 0)
      break;
    uint32_t budget_ms = (uint32_t)(budget_us / LF_US_PER_MS);
    if (budget_ms < remaining_ms)
      remaining_ms = budget_ms;
  }
  return rf_frontend_is_lf_shutting_down() ? ESP_ERR_INVALID_STATE : ESP_OK;
}

esp_err_t lf_rfid_modulation_test(uint32_t rate_hz,
                                  uint32_t duration_ms,
                                  lf_rfid_field_report_t *external_field) {
  if (!begin_control())
    return ESP_ERR_INVALID_STATE;
  if (!external_field || rate_hz < LF_RFID_MOD_RATE_MIN_HZ || rate_hz > LF_RFID_MOD_RATE_MAX_HZ ||
      duration_ms < LF_RFID_MOD_DURATION_MIN_MS || duration_ms > LF_RFID_MOD_DURATION_MAX_MS) {
    return finish_control(ESP_ERR_INVALID_ARG);
  }
  if (!s_initialized || s_field_on || s_is_paused || s_needs_stop || s_has_passive_claim ||
      rf_frontend_get_mode() != RF_FRONTEND_IDLE) {
    return finish_control(ESP_ERR_INVALID_STATE);
  }

  esp_err_t err = rf_frontend_claim(RF_FRONTEND_LF_125KHZ);
  if (err != ESP_OK)
    return finish_control(err);
  s_has_passive_claim = true;
  err = measure_passive(LF_EXTERNAL_CHECK_MS, external_field);
  if (err != ESP_OK || !external_field->carrier_present) {
    err = err == ESP_OK ? ESP_ERR_NOT_FOUND : err;
    goto cleanup;
  }

  if (rf_frontend_is_lf_shutting_down()) {
    err = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  s_restore_load_route = true;
  s_generated_hz = 0;
  err = lf_rfid_output_restore_low(GPIO_RFID_LF_COIL_PIN);
  if (err == ESP_OK)
    err = ledc_set_pin(GPIO_RFID_LF_MOD_PIN, LF_LEDC_MODE, LF_LEDC_CHANNEL);
  if (err == ESP_OK)
    err = ledc_set_freq(LF_LEDC_MODE, LF_LEDC_TIMER, rate_hz);
  uint32_t actual_hz;
  if (err == ESP_OK)
    err = read_timer_frequency(rate_hz, &actual_hz);
  if (err != ESP_OK) {
    goto cleanup;
  }
  err = ledc_set_duty(LF_LEDC_MODE, LF_LEDC_CHANNEL, LF_RFID_TIMER_PERIOD_TICKS / 2U);
  if (err == ESP_OK && rf_frontend_is_lf_shutting_down())
    err = ESP_ERR_INVALID_STATE;
  if (err == ESP_OK) {
    err = ledc_update_duty(LF_LEDC_MODE, LF_LEDC_CHANNEL);
  }
  if (err == ESP_OK)
    err = wait_load_test(duration_ms);

cleanup: {
  esp_err_t cleanup = stop_field();
  return finish_control(cleanup == ESP_OK ? err : cleanup);
}
}

esp_err_t lf_rfid_capture_edges(uint32_t duration_ms,
                                lf_rfid_edge_t *edges,
                                size_t capacity,
                                size_t *out_count) {
  if (!rf_frontend_can_access(RF_FRONTEND_LF_125KHZ)) {
    return ESP_ERR_INVALID_STATE;
  }
  if (edges == NULL || out_count == NULL || capacity == 0 || capacity > LF_RFID_RAW_MAX_EDGES ||
      duration_ms == 0 || duration_ms > LF_RFID_MEASURE_MAX_MS) {
    return ESP_ERR_INVALID_ARG;
  }
  *out_count = 0;
  if (!s_initialized || !s_field_on || s_needs_stop || s_counter_enabled) {
    return ESP_ERR_INVALID_STATE;
  }

  reset_measurement_state();
  portENTER_CRITICAL(&s_data_lock);
  s_capture.capture = edges;
  s_capture.capture_capacity = capacity;
  portEXIT_CRITICAL(&s_data_lock);
  esp_err_t error = set_measurement_interrupts(true);
  if (error == ESP_OK)
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
  esp_err_t cleanup = finish_measurement();
  if (cleanup != ESP_OK) {
    s_needs_stop = true;
    ESP_LOGE(TAG, "LF input cleanup retained: %s", esp_err_to_name(cleanup));
    return cleanup;
  }
  if (error != ESP_OK)
    return error;
  *out_count = s_capture.capture_count;
  return (*out_count != 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t
lf_rfid_sample_read(uint32_t timeout_ms, uint8_t *samples, size_t capacity, size_t *out_count) {
  if (samples == NULL || out_count == NULL || timeout_ms < LF_RFID_SAMPLE_MIN_MS ||
      timeout_ms > LF_RFID_SAMPLE_MAX_MS) {
    return ESP_ERR_INVALID_ARG;
  }
  *out_count = 0;
  if (!rf_frontend_can_access(RF_FRONTEND_LF_125KHZ) || !s_initialized || !s_field_on) {
    return ESP_ERR_INVALID_STATE;
  }

  size_t sample_count = ((size_t)timeout_ms * LF_US_PER_MS) / LF_RFID_SAMPLE_PERIOD_US;
  if (sample_count > LF_RFID_SAMPLE_CAPACITY) {
    sample_count = LF_RFID_SAMPLE_CAPACITY;
  }
  if (sample_count > capacity)
    return ESP_ERR_INVALID_SIZE;

  vTaskDelay(pdMS_TO_TICKS(LF_SETTLE_MS));
  int64_t next_sample = esp_timer_get_time();
  for (size_t i = 0; i < sample_count; i++) {
    next_sample += LF_RFID_SAMPLE_PERIOD_US;
    int64_t remaining = next_sample - esp_timer_get_time();
    if (remaining > 0) {
      esp_rom_delay_us((uint32_t)remaining);
    }
    samples[i] = (uint8_t)gpio_get_level(GPIO_RFID_LF_DATA_PIN);
  }

  *out_count = sample_count;
  return ESP_OK;
}

esp_err_t lf_rfid_self_test(lf_rfid_self_test_t *out) {
  if (!rf_frontend_can_access(RF_FRONTEND_LF_125KHZ)) {
    return ESP_ERR_INVALID_STATE;
  }
  if (out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(out, 0, sizeof(*out));
  ESP_RETURN_ON_ERROR(lf_rfid_init(), TAG, "init failed");

  esp_err_t err = lf_rfid_field_stop_checked();
  if (err == LF_RFID_ERR_OUTPUT_HIGH) {
    out->is_idle_high = true;
    return ESP_ERR_INVALID_RESPONSE;
  }
  ESP_RETURN_ON_ERROR(err, TAG, "initial shutdown not confirmed");
  lf_rfid_idle_levels_t levels;
  err = lf_rfid_check_idle_outputs(&levels);
  if (err != ESP_OK) {
    out->is_idle_high = err == LF_RFID_ERR_OUTPUT_HIGH;
    return out->is_idle_high ? ESP_ERR_INVALID_RESPONSE : err;
  }
  out->gpio_static_ok = true;
  lf_rfid_field_report_t external = {0};
  err = lf_rfid_listen_external(LF_EXTERNAL_CHECK_MS, &external);
  if (err != ESP_OK) {
    out->is_idle_high = err == LF_RFID_ERR_OUTPUT_HIGH;
    return err;
  }
  if (external.carrier_present || lf_rfid_external_field_present(external.measured_hz)) {
    ESP_LOGW(TAG, "External LF field detected; active self-test refused");
    return ESP_ERR_INVALID_STATE;
  }
  err = lf_rfid_field_start(LF_RFID_NOMINAL_HZ, LF_RFID_DEFAULT_DUTY_PERMILLE);
  if (err != ESP_OK) {
    out->is_idle_high = err == LF_RFID_ERR_OUTPUT_HIGH;
    return err;
  }
  vTaskDelay(pdMS_TO_TICKS(LF_SETTLE_MS));
  err = lf_rfid_measure(LF_SELF_TEST_MS, &out->field);
  esp_err_t cleanup = lf_rfid_field_stop_checked();
  if (cleanup != ESP_OK) {
    out->field = (lf_rfid_field_report_t){0};
    out->is_idle_high = cleanup == LF_RFID_ERR_OUTPUT_HIGH;
    if (!out->is_idle_high) {
      ESP_LOGE(TAG, "Self-test shutdown not confirmed: %s", esp_err_to_name(cleanup));
    }
    return cleanup;
  }
  if (err != ESP_OK) {
    return err;
  }

  out->carrier_present = out->field.carrier_present;
  int64_t error = out->field.frequency_error_ppm;
  if (error < 0) {
    error = -error;
  }
  out->frequency_ok = out->carrier_present && error <= LF_SELF_TEST_MAX_PPM;
  return (out->gpio_static_ok && out->carrier_present && out->frequency_ok)
             ? ESP_OK
             : ESP_ERR_INVALID_RESPONSE;
}
