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

#include "battery_service.h"

#include <stdatomic.h>
#include <string.h>
#include "bq27220.h"
#include "power_profile.h"
#include "pin_def.h"
#include "led_control.h"
#include "usb_power.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "esp_log.h"
#include "nvs.h"
#include "esp_timer.h"

static const char *TAG = "BATTERY_SVC";
typedef enum {
  TURBO_MODE_AUTO = 0,
  TURBO_MODE_MANUAL_ON,
  TURBO_MODE_MANUAL_OFF,
} turbo_mode_t;
static atomic_bool s_lab_charge;
static atomic_int s_turbo_mode = TURBO_MODE_AUTO;
static unsigned s_auto_turbo_cooldown;

#define POLL_INTERVAL_MS             1000
#define AUTO_TURBO_COOLDOWN_POLLS    30
#define AUTO_TURBO_MIN_ADVERTISED_MA 1500U
#define CHG_OFF_DEBOUNCE 3 // not-charging polls (while still plugged) before dropping the flag
#define TASK_STACK       4096
#define SOC_STEP_MAX     1
#define SOC_UPDATE_POLLS 30
#define SOC_SETTLE_POLLS 30
#define SOC_FILTER_SCALE 256
#define SOC_MAX_PARTIAL  99
#define SOC_FULL_PERCENT 100
#define SOC_EMA_DEN      4  // EMA: ema = (ema*3 + raw)/4 (rejects load sag)
#define LOW_ENTER_PCT    15 // latch "low" at/below this SoC
#define LOW_EXIT_PCT     20 // release "low" at/above this SoC (hysteresis)
#define LOW_ENTER_MV     3300
#define LOW_EXIT_MV      3500
#define CHARGE_LIMIT_DEFAULT_MA    900U
#define CHARGE_LIMIT_NVS_NAMESPACE "battery"
#define CHARGE_LIMIT_NVS_KEY       "charge_limit"
static const uint16_t s_charge_limit_options[BATTERY_SERVICE_LIMIT_COUNT] = {
    300, 500, 600, 700, 900};
static atomic_uint s_charge_limit_ma = CHARGE_LIMIT_DEFAULT_MA;
#define PACK_NOMINAL_MV           3700
#define PACK_604858_RECOVERY_MA   20
#define BATTERY_SAMPLE_MAX_AGE_US 5000000LL
#define BATTERY_VOLTAGE_FLOOR_MV  2304U
#define BATTERY_VOLTAGE_MAX_MV    4250U

typedef struct {
  int soc;
  int ema_scaled;
  int anchor_soc;
  int anchor_raw;
  unsigned stable_polls;
  unsigned settle_polls;
  bool has_sample;
  bool on_usb;
  bool charging;
} battery_service_filter_t;

static battery_snapshot_t s_snap; // guarded by s_mtx once the task is running
static SemaphoreHandle_t s_mtx = NULL;
static bool s_started = false;
static int64_t s_sampled_at_us;
static uint32_t s_sample_id;
static battery_charge_snapshot_t s_charge;
static bool s_charge_requested = true;
static SemaphoreHandle_t s_charge_control;
static const battery_service_profile_t BATTERY_PROFILES[] = {
    {BATTERY_SERVICE_DEFAULT_PROFILE,
     "Generic",
     POWER_PROFILE_CAPACITY_MAH,
     PACK_NOMINAL_MV,
     0,
     POWER_PROFILE_CHARGE_GUARDED},
    {"generic_2000",
     "Generic",
     POWER_PROFILE_CAPACITY_SMALL_MAH,
     PACK_NOMINAL_MV,
     0,
     POWER_PROFILE_CHARGE_GUARDED},
    {"knlypow_604858",
     "KNLYPOW 604858",
     POWER_PROFILE_CAPACITY_SMALL_MAH,
     PACK_NOMINAL_MV,
     PACK_604858_RECOVERY_MA,
     POWER_PROFILE_CHARGE_604858},
};
#define BATTERY_PROFILES_COUNT (sizeof(BATTERY_PROFILES) / sizeof(BATTERY_PROFILES[0]))
static atomic_uint_least32_t s_profile_index;

static int filter_soc(battery_service_filter_t *filter, const bq25896_telem_t *sample);

const battery_service_profile_t *battery_service_profile_at(uint32_t index) {
  return index < BATTERY_PROFILES_COUNT ? &BATTERY_PROFILES[index] : NULL;
}

const battery_service_profile_t *battery_service_profile_find(const char *id) {
  if (id == NULL)
    return NULL;
  for (uint32_t index = 0; index < BATTERY_PROFILES_COUNT; ++index) {
    if (strcmp(id, BATTERY_PROFILES[index].id) == 0)
      return &BATTERY_PROFILES[index];
  }
  return NULL;
}

const battery_service_profile_t *battery_service_profile_get(void) {
  return &BATTERY_PROFILES[atomic_load_explicit(&s_profile_index, memory_order_relaxed)];
}

esp_err_t battery_service_set_profile(const char *id) {
  const battery_service_profile_t *profile = battery_service_profile_find(id);
  if (profile == NULL)
    return ESP_ERR_INVALID_ARG;
  atomic_store_explicit(
      &s_profile_index, (uint32_t)(profile - BATTERY_PROFILES), memory_order_relaxed);
  return ESP_OK;
}

uint16_t battery_service_capacity_mah(void) {
  return battery_service_profile_get()->capacity_mah;
}

bool battery_service_get_charge(battery_charge_snapshot_t *out) {
  if (out == NULL || s_mtx == NULL || xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) != pdTRUE)
    return false;
  *out = s_charge;
  if (esp_timer_get_time() - s_sampled_at_us > BATTERY_SAMPLE_MAX_AGE_US) {
    out->valid = false;
    out->current_valid = false;
    out->voltage_valid = false;
    out->status = "Battery data stale";
  }
  xSemaphoreGive(s_mtx);
  return out->valid;
}

esp_err_t battery_service_request_charge(bool enable) {
  if (!s_started || s_mtx == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  s_charge_requested = enable;
  s_charge.requested = enable;
  xSemaphoreGive(s_mtx);
  return ESP_OK;
}

#define BATTERY_RESTORE_LOCK_MS 3000U

uint16_t battery_service_charge_limit_option(uint32_t index) {
  return index < BATTERY_SERVICE_LIMIT_COUNT ? s_charge_limit_options[index] : 0;
}

uint16_t battery_service_charge_limit(void) {
  return atomic_load(&s_charge_limit_ma);
}

static bool charge_limit_valid(uint16_t limit_ma) {
  for (uint32_t i = 0; i < BATTERY_SERVICE_LIMIT_COUNT; ++i)
    if (s_charge_limit_options[i] == limit_ma)
      return true;
  return false;
}

esp_err_t battery_service_set_charge_limit(uint16_t limit_ma) {
  if (!charge_limit_valid(limit_ma))
    return ESP_ERR_INVALID_ARG;
  if (!s_started || s_charge_control == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_charge_control, pdMS_TO_TICKS(BATTERY_RESTORE_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  nvs_handle_t handle;
  esp_err_t result = nvs_open(CHARGE_LIMIT_NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (result == ESP_OK) {
    result = bq25896_stop_charge();
    if (result == ESP_OK)
      result = nvs_set_u16(handle, CHARGE_LIMIT_NVS_KEY, limit_ma);
    if (result == ESP_OK)
      result = nvs_commit(handle);
    nvs_close(handle);
  }
  if (result == ESP_OK)
    atomic_store(&s_charge_limit_ma, limit_ma);
  xSemaphoreGive(s_charge_control);
  return result;
}

bool battery_service_lab_charge_enabled(void) {
  return atomic_load(&s_lab_charge);
}

esp_err_t battery_service_set_lab_charge(bool enable) {
  if (!s_started || s_charge_control == NULL || s_mtx == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_charge_control, pdMS_TO_TICKS(BATTERY_RESTORE_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  esp_err_t result = ESP_ERR_NOT_SUPPORTED;
  if (!enable || battery_service_profile_get()->charge_profile == POWER_PROFILE_CHARGE_604858)
    result = bq25896_configure_lab_charge(enable);
  if (result == ESP_OK) {
    atomic_store(&s_lab_charge, enable);
    atomic_store(&s_turbo_mode, enable ? TURBO_MODE_MANUAL_ON : TURBO_MODE_MANUAL_OFF);
    if (enable) {
      s_auto_turbo_cooldown = 0;
      xSemaphoreTake(s_mtx, portMAX_DELAY);
      s_charge_requested = true;
      s_charge.requested = true;
      xSemaphoreGive(s_mtx);
    }
  } else {
    (void)bq25896_stop_charge();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_charge_requested = false;
    s_charge.requested = false;
    xSemaphoreGive(s_mtx);
  }
  xSemaphoreGive(s_charge_control);
  return result;
}

esp_err_t battery_service_restore_profile(void) {
  if (!s_started || s_charge_control == NULL || s_mtx == NULL)
    return ESP_ERR_INVALID_STATE;
  if (battery_service_profile_get()->charge_profile != POWER_PROFILE_CHARGE_604858)
    return ESP_ERR_NOT_SUPPORTED;
  if (xSemaphoreTake(s_charge_control, pdMS_TO_TICKS(BATTERY_RESTORE_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_charge_requested = false;
  s_charge.requested = false;
  xSemaphoreGive(s_mtx);
  esp_err_t result = bq25896_stop_charge();
  if (result == ESP_OK)
    result = bq25896_restore_confirmed_604858();
  if (result == ESP_OK) {
    atomic_store(&s_lab_charge, false);
    atomic_store(&s_turbo_mode, TURBO_MODE_AUTO);
    s_auto_turbo_cooldown = 0;
  }
  xSemaphoreGive(s_charge_control);
  return result;
}

#ifdef CONFIG_HIGHBOY_BOARD_V203
static const char *charge_block_reason(const bq25896_telem_t *t, power_profile_charge_t profile) {
  if (!t->adc_valid)
    return "Battery reading unavailable";
  if (!t->power_good)
    return "Connect USB to charge";
  if (t->vbat_mv <= 2304)
    return "Battery not detected";
  if (t->is_recovery_required || t->vbat_mv <= POWER_PROFILE_CUTOFF_MV)
    return "Low cell: recovery unsupported";
  uint16_t minimum_mv = power_profile_charge_min_mv(profile);
  if (minimum_mv == 0)
    return "Battery profile invalid";
  if (t->vbat_mv < minimum_mv)
    return "Battery voltage too low";
  if (t->vbat_mv > 4200)
    return "Battery voltage too high";
  if (t->fault_live)
    return "Charger fault";
  if (t->ts_milli_pct < 50000 || t->ts_milli_pct > 65000)
    return "Temperature input outside range";
  if (t->otg_enabled)
    return "Disable USB power output";
  if (t->charge_current_limit_ma > power_profile_current_ceiling_ma(profile) ||
      t->charge_voltage_limit_mv > 4176 || t->ichg_ma > power_profile_current_adc_max_ma(profile))
    return "Charge limits invalid";
  return NULL;
}

static bool charger_supports_turbo(const bq25896_telem_t *t) {
  usb_power_snapshot_t usb = {0};
  if (!usb_power_get(&usb) || !usb.is_source_valid || !usb.is_attached ||
      usb.source_error != ESP_OK || usb.input_error != ESP_OK ||
      usb.advertised_ma < AUTO_TURBO_MIN_ADVERTISED_MA || usb.applied_ma < BQ25896_USB_BOARD_MAX_MA)
    return false;
  if (t->input_current_limit_ma < BQ25896_USB_BOARD_MAX_MA)
    return false;
  if (t->input_voltage_dpm || t->thermal_regulation)
    return false;
  if (t->ico_enabled && t->ico_optimized && t->effective_input_limit_ma < BQ25896_USB_BOARD_MAX_MA)
    return false;
  return true;
}

static void battery_pack_task(void *arg) {
  (void)arg;
  bool low = false;
  battery_service_filter_t voltage_filter = {0};
  const char *last_status = NULL;
  for (;;) {
    xSemaphoreTake(s_charge_control, portMAX_DELAY);
    bool requested;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    requested = s_charge_requested;
    xSemaphoreGive(s_mtx);
    battery_charge_snapshot_t next = {
        .requested = requested, .soc = -1, .status = "Charger unavailable"};
    esp_err_t error = bq25896_read_telemetry(&next.charger);
    power_profile_charge_t profile = battery_service_profile_get()->charge_profile;
    if (error == ESP_OK && !next.charger.power_good) {
      s_auto_turbo_cooldown = 0;
      if (atomic_load(&s_turbo_mode) == TURBO_MODE_MANUAL_OFF)
        atomic_store(&s_turbo_mode, TURBO_MODE_AUTO);
    } else if (s_auto_turbo_cooldown > 0) {
      --s_auto_turbo_cooldown;
    }
    if (error == ESP_OK && requested && next.charger.adc_valid && next.charger.power_good &&
        !next.charger.otg_enabled) {
      bool input_changed = false;
      error = bq25896_prepare_charge_input(&input_changed);
      if (error != ESP_OK) {
        next.status = "USB charge input setup failed";
      } else if (input_changed) {
        ESP_LOGI(TAG, "Restored USB charge input threshold to 4500 mV");
        led_signal_info();
        error = bq25896_read_telemetry(&next.charger);
      }
    }
    int turbo_mode = atomic_load(&s_turbo_mode);
    bool lab_eligible = error == ESP_OK && requested && profile == POWER_PROFILE_CHARGE_604858 &&
                        charge_block_reason(&next.charger, POWER_PROFILE_CHARGE_604858_LAB) == NULL;
    bool want_turbo = false;
    if (turbo_mode == TURBO_MODE_MANUAL_ON)
      want_turbo = lab_eligible;
    else if (turbo_mode == TURBO_MODE_AUTO)
      want_turbo = lab_eligible && charger_supports_turbo(&next.charger);
    if (atomic_load(&s_lab_charge) && !want_turbo) {
      bool input_throttled = error == ESP_OK && requested && next.charger.power_good &&
                             (next.charger.input_voltage_dpm || next.charger.thermal_regulation ||
                              (next.charger.ico_enabled && next.charger.ico_optimized &&
                               next.charger.effective_input_limit_ma < BQ25896_USB_BOARD_MAX_MA));
      esp_err_t reset = bq25896_configure_lab_charge(false);
      if (reset == ESP_OK) {
        atomic_store(&s_lab_charge, false);
        if (turbo_mode == TURBO_MODE_MANUAL_ON)
          atomic_store(&s_turbo_mode, TURBO_MODE_AUTO);
        if (input_throttled) {
          // Prevent 960/384 mA oscillation if VINDPM recovers at the lower charge current.
          s_auto_turbo_cooldown = AUTO_TURBO_COOLDOWN_POLLS;
        }
        ESP_LOGI(TAG, "Turbo charge disabled; standard 384 mA restored");
        led_signal_info();
        error = bq25896_read_telemetry(&next.charger);
      } else {
        error = reset;
        next.status = "Lab charge reset failed";
      }
    } else if (!atomic_load(&s_lab_charge) && want_turbo && turbo_mode == TURBO_MODE_AUTO &&
               s_auto_turbo_cooldown == 0) {
      esp_err_t enable_err = bq25896_configure_lab_charge(true);
      if (enable_err == ESP_OK) {
        atomic_store(&s_lab_charge, true);
        ESP_LOGI(TAG,
                 "Auto turbo charge enabled: 960 mA target (input=%u mA)",
                 next.charger.input_current_limit_ma);
        led_signal_info();
        error = bq25896_read_telemetry(&next.charger);
      } else {
        s_auto_turbo_cooldown = AUTO_TURBO_COOLDOWN_POLLS;
        // Refresh telemetry so the failed enable's stopped charger state is not masked as active.
        bq25896_telem_t refreshed;
        if (bq25896_read_telemetry(&refreshed) == ESP_OK)
          next.charger = refreshed;
        error = enable_err;
        next.status = "Turbo charge enable failed";
      }
    }
    if (atomic_load(&s_lab_charge) && profile == POWER_PROFILE_CHARGE_604858)
      profile = POWER_PROFILE_CHARGE_604858_LAB;
    if (error == ESP_OK) {
      uint16_t target_ma = battery_service_charge_limit();
      uint16_t ceiling_ma = power_profile_current_ceiling_ma(profile);
      if (target_ma > ceiling_ma)
        target_ma = ceiling_ma;
      target_ma = target_ma / POWER_PROFILE_BQ_CURRENT_STEP_MA * POWER_PROFILE_BQ_CURRENT_STEP_MA;
      if (next.charger.charge_current_limit_ma != target_ma) {
        error = bq25896_set_profile_current_limit(target_ma, profile);
        if (error == ESP_OK)
          error = bq25896_read_telemetry(&next.charger);
        if (error != ESP_OK) {
          (void)bq25896_stop_charge();
          next.status = "Charge limit update failed";
        }
      }
    }
    if (error == ESP_OK) {
      next.valid = true;
      const char *blocked = charge_block_reason(&next.charger, profile);
      bool desired = requested && blocked == NULL;
      if (next.charger.charge_enabled != desired) {
        error = bq25896_set_charge_enable_for_profile(desired, profile);
        if (error == ESP_OK)
          error = bq25896_read_telemetry(&next.charger);
        if (error == ESP_OK) {
          blocked = charge_block_reason(&next.charger, profile);
          if (blocked != NULL && next.charger.charge_enabled) {
            error = bq25896_stop_charge();
            if (error == ESP_OK)
              error = bq25896_read_telemetry(&next.charger);
          }
        }
      }
      if (error != ESP_OK) {
        (void)bq25896_stop_charge();
        next.valid = false;
        next.status = "Charge control failed";
      } else if (blocked != NULL)
        next.status = blocked;
      else if (!requested)
        next.status = "Charging paused";
      else if (next.charger.chg == CHARGE_STATUS_CHARGE_DONE)
        next.status = "Charge complete";
      else if (next.charger.charging && next.charger.input_voltage_dpm)
        next.status = "Charging limited by USB voltage";
      else if (next.charger.charging && next.charger.input_current_dpm)
        next.status = "Charging limited by USB current";
      else if (next.charger.charging && next.charger.thermal_regulation)
        next.status = "Charging limited by charger temperature";
      else if (next.charger.charging)
        next.status = atomic_load(&s_lab_charge) ? "Charging with selected limit" : "Charging";
      else
        next.status = "Charge enabled - waiting";
      bq27220_sample_t gauge = {0};
      bool model_read = bq27220_read_sample(&gauge) == ESP_OK;
      bool electrical_read = model_read || bq27220_read_electrical(&gauge) == ESP_OK;
      if (electrical_read && gauge.voltage_mv > BATTERY_VOLTAGE_FLOOR_MV &&
          gauge.voltage_mv <= BATTERY_VOLTAGE_MAX_MV) {
        next.voltage_from_gauge = true;
        next.battery_voltage_mv = gauge.voltage_mv;
        next.current_valid = true;
        next.battery_current_ma = gauge.current_ma;
        if (model_read && POWER_PROFILE_GAUGE_QUALIFIED && gauge.soc_pct <= 100 &&
            gauge.voltage_mv >= 3000 && gauge.design_mah == battery_service_capacity_mah() &&
            gauge.full_mah > 0 && gauge.remaining_mah <= gauge.full_mah) {
          next.gauge_valid = true;
          next.soc = gauge.soc_pct;
        }
      }
    } else {
      (void)bq25896_stop_charge();
    }
    if (!next.voltage_from_gauge)
      next.battery_voltage_mv = next.charger.vbat_mv;
    bool voltage_valid = next.valid && (next.voltage_from_gauge || next.charger.adc_valid) &&
                         next.battery_voltage_mv > BATTERY_VOLTAGE_FLOOR_MV &&
                         next.battery_voltage_mv <= BATTERY_VOLTAGE_MAX_MV;
    next.voltage_valid = voltage_valid;
    if (!voltage_valid) {
      next.soc = -1;
      if (next.valid && next.charger.adc_valid)
        voltage_filter = (battery_service_filter_t){0};
    } else if (!next.gauge_valid) {
      bq25896_telem_t display_sample = next.charger;
      display_sample.vbat_mv = next.battery_voltage_mv;
      display_sample.soc = bq25896_get_battery_percentage(display_sample.vbat_mv);
      next.soc = filter_soc(&voltage_filter, &display_sample);
    }
    if (!voltage_valid || next.charger.power_good)
      low = false;
    else if (next.gauge_valid ? next.soc <= LOW_ENTER_PCT : next.battery_voltage_mv <= LOW_ENTER_MV)
      low = true;
    else if (next.gauge_valid ? next.soc >= LOW_EXIT_PCT : next.battery_voltage_mv >= LOW_EXIT_MV)
      low = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_sampled_at_us = esp_timer_get_time();
    next.sampled_at_us = s_sampled_at_us;
    s_charge = next;
    s_snap = (battery_snapshot_t){.sample_id = ++s_sample_id,
                                  .voltage_from_gauge = next.voltage_from_gauge,
                                  .soc = next.soc,
                                  .is_soc_estimated = voltage_valid && !next.gauge_valid,
                                  .vbat_mv = next.battery_voltage_mv,
                                  .present = voltage_valid,
                                  .charging = next.valid && next.charger.charging,
                                  .vbus_present = next.valid && next.charger.power_good,
                                  .low = low,
                                  .valid = next.valid && (next.charger.adc_valid || voltage_valid),
                                  .chg = next.charger.chg};
    xSemaphoreGive(s_mtx);
    xSemaphoreGive(s_charge_control);
    led_power_state_t led_state = LED_POWER_OFF;
    if (next.valid && next.charger.power_good) {
      if (next.charger.charging)
        led_state = LED_POWER_CHARGING;
      else if (next.charger.chg == CHARGE_STATUS_CHARGE_DONE)
        led_state = LED_POWER_FULL;
      else if (next.requested)
        led_state = LED_POWER_BLOCKED;
    } else if (low)
      led_state = LED_POWER_LOW;
    led_set_power_state(led_state);
    if (last_status != next.status) {
      if (led_state == LED_POWER_BLOCKED || !next.valid) {
        ESP_LOGW(TAG, "%s", next.status);
        led_signal_warning();
      } else {
        ESP_LOGI(TAG, "%s", next.status);
        led_signal_info();
      }
      last_status = next.status;
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
  }
}
#endif

static int clamp_pct(int v) {
  if (v < 0)
    return 0;
  if (v > 100)
    return 100;
  return v;
}

static int step_toward(int prev, int target) {
  int d = target - prev;
  if (d > SOC_STEP_MAX)
    d = SOC_STEP_MAX;
  else if (d < -SOC_STEP_MAX)
    d = -SOC_STEP_MAX;
  return prev + d;
}

static int filter_soc(battery_service_filter_t *filter, const bq25896_telem_t *sample) {
  int raw = clamp_pct(sample->soc);
  if (sample->chg != CHARGE_STATUS_CHARGE_DONE && raw > SOC_MAX_PARTIAL)
    raw = SOC_MAX_PARTIAL;
  if (!filter->has_sample) {
    filter->soc = raw;
    filter->ema_scaled = raw * SOC_FILTER_SCALE;
    filter->anchor_soc = raw;
    filter->anchor_raw = raw;
    filter->has_sample = true;
    filter->on_usb = sample->power_good;
    filter->charging = sample->charging;
    return filter->soc;
  }
  if (filter->on_usb != sample->power_good || filter->charging != sample->charging) {
    filter->on_usb = sample->power_good;
    filter->charging = sample->charging;
    filter->settle_polls = SOC_SETTLE_POLLS;
    filter->stable_polls = 0;
    filter->ema_scaled = raw * SOC_FILTER_SCALE;
  }
  if (filter->settle_polls != 0) {
    filter->ema_scaled += (raw * SOC_FILTER_SCALE - filter->ema_scaled) / SOC_EMA_DEN;
    if (--filter->settle_polls == 0) {
      // Preserve charge across the power-source voltage step, not just its display delay.
      filter->anchor_soc = filter->soc;
      filter->anchor_raw = (filter->ema_scaled + SOC_FILTER_SCALE / 2) / SOC_FILTER_SCALE;
    }
    return filter->soc;
  }
  filter->ema_scaled += (raw * SOC_FILTER_SCALE - filter->ema_scaled) / SOC_EMA_DEN;
  if (++filter->stable_polls < SOC_UPDATE_POLLS)
    return filter->soc;
  filter->stable_polls = 0;
  int filtered = (filter->ema_scaled + SOC_FILTER_SCALE / 2) / SOC_FILTER_SCALE;
  int target = filter->anchor_soc;
  if (filtered < filter->anchor_raw && filter->anchor_raw > 0) {
    target = (filtered * filter->anchor_soc + filter->anchor_raw / 2) / filter->anchor_raw;
  } else if (filtered > filter->anchor_raw && filter->anchor_raw < SOC_FULL_PERCENT) {
    int range = SOC_FULL_PERCENT - filter->anchor_raw;
    target +=
        ((filtered - filter->anchor_raw) * (SOC_FULL_PERCENT - filter->anchor_soc) + range / 2) /
        range;
  }
  if (target > SOC_MAX_PARTIAL && filter->soc < SOC_FULL_PERCENT)
    target = SOC_MAX_PARTIAL;
  if (sample->power_good && sample->chg == CHARGE_STATUS_CHARGE_DONE)
    target = SOC_FULL_PERCENT;
  else if (!sample->charging && target > filter->soc)
    target = filter->soc;
  filter->soc = step_toward(filter->soc, target);
  return filter->soc;
}

static void battery_task(void *arg) {
  (void)arg;
  int soc = s_snap.soc;
  battery_service_filter_t filter = {
      .soc = s_snap.soc,
      .ema_scaled = s_snap.soc * SOC_FILTER_SCALE,
      .anchor_soc = s_snap.soc,
      .anchor_raw = s_snap.soc,
      .has_sample = s_snap.valid,
      .on_usb = s_snap.vbus_present,
      .charging = s_snap.charging,
  };
  bool low = s_snap.low;
  bool charging_disp = s_snap.charging; // debounced charging shown to the UI
  int chg_off = 0;
  int read_failures = 0;
  bool first = true;

  for (;;) {
    // Allow the first continuous ADC conversion to finish.
    vTaskDelay(pdMS_TO_TICKS(first ? 1200 : POLL_INTERVAL_MS));
    first = false;

    bq25896_telem_t t;
    esp_err_t read_err = bq25896_read_telemetry(&t);
    if (read_err != ESP_OK) {
      if (++read_failures >= 3) {
        ESP_LOGW(TAG,
                 "charger telemetry failed 3x (%s); reapplying runtime config",
                 esp_err_to_name(read_err));
        (void)bq25896_reapply_runtime_config();
        read_failures = 0;
      }
      continue;
    }
    read_failures = 0;

    // A charger watchdog/POR would clear continuous conversion. Repair it
    // before accepting default 2.304-V ADC codes as real battery data.
    if (!t.adc_valid) {
      ESP_LOGW(TAG, "charger ADC invalid; checking runtime configuration");
      (void)bq25896_reapply_runtime_config();
      continue;
    }

    soc = filter_soc(&filter, &t);

    // Low-battery hysteresis: never low while charging or on external power;
    // otherwise latch below LOW_ENTER_PCT, release at/above LOW_EXIT_PCT.
    if (t.charging || t.power_good)
      low = false;
    else if (soc <= LOW_ENTER_PCT || t.soc <= LOW_ENTER_PCT)
      low = true;
    else if (soc >= LOW_EXIT_PCT && t.soc >= LOW_EXIT_PCT)
      low = false;

    // Debounce charging so the icon/bolt doesn't flicker when the charger
    // cycles (e.g. pre-charge on a marginal cell): turn ON immediately; turn
    // OFF immediately when unplugged; but require a few consecutive
    // not-charging polls to drop it while still on external power.
    if (t.charging) {
      charging_disp = true;
      chg_off = 0;
    } else if (!t.power_good) {
      charging_disp = false;
      chg_off = 0;
    } else if (++chg_off >= CHG_OFF_DEBOUNCE) {
      charging_disp = false;
    }

    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
      s_sampled_at_us = esp_timer_get_time();
      s_snap.sample_id = ++s_sample_id;
      s_snap.soc = soc;
      s_snap.is_soc_estimated = true;
      s_snap.vbat_mv = t.vbat_mv;
      s_snap.present = bq25896_is_present();
      s_snap.charging = charging_disp;
      s_snap.vbus_present = t.power_good;
      s_snap.low = low;
      s_snap.chg = t.chg;
      s_snap.valid = true;
      xSemaphoreGive(s_mtx);
    }
  }
}

void battery_service_init(void) {
  if (s_started)
    return;

  s_mtx = xSemaphoreCreateMutex();
  if (s_mtx == NULL) {
    ESP_LOGE(TAG, "mutex alloc failed");
    return;
  }

#ifdef CONFIG_HIGHBOY_BOARD_V203
  s_charge_control = xSemaphoreCreateMutex();
  if (s_charge_control == NULL) {
    vSemaphoreDelete(s_mtx);
    s_mtx = NULL;
    return;
  }
  nvs_handle_t limit_handle;
  esp_err_t limit_error = nvs_open(CHARGE_LIMIT_NVS_NAMESPACE, NVS_READONLY, &limit_handle);
  if (limit_error == ESP_OK) {
    uint16_t saved_ma = 0;
    limit_error = nvs_get_u16(limit_handle, CHARGE_LIMIT_NVS_KEY, &saved_ma);
    nvs_close(limit_handle);
    if (limit_error == ESP_OK && charge_limit_valid(saved_ma))
      atomic_store(&s_charge_limit_ma, saved_ma);
  }
  if (limit_error != ESP_OK && limit_error != ESP_ERR_NVS_NOT_FOUND)
    ESP_LOGW(TAG, "Charge limit load failed: %s", esp_err_to_name(limit_error));
  if (xTaskCreatePinnedToCore(battery_pack_task,
                              "battery_svc",
                              TASK_STACK,
                              NULL,
                              SYS_PRIO_BACKGROUND,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    vSemaphoreDelete(s_charge_control);
    s_charge_control = NULL;
    vSemaphoreDelete(s_mtx);
    s_mtx = NULL;
    ESP_LOGE(TAG, "battery task create failed");
    return;
  }
  s_started = true;
  ESP_LOGI(TAG, "Guarded charge service: <=384 mA / 4176 mV; board NTC is not cell temperature");
  return;
#endif

  // One synchronous read so the first UI paint already has real data.
  bq25896_telem_t t;
  if (bq25896_read_telemetry(&t) == ESP_OK && t.adc_valid) {
    battery_service_filter_t filter = {0};
    s_snap.soc = filter_soc(&filter, &t);
    s_snap.is_soc_estimated = true;
    s_snap.vbat_mv = t.vbat_mv;
    s_snap.present = bq25896_is_present();
    s_snap.charging = t.charging;
    s_snap.vbus_present = t.power_good;
    s_snap.low = (!t.charging && !t.power_good && s_snap.soc <= LOW_ENTER_PCT);
    s_snap.chg = t.chg;
    s_snap.valid = true;
  }

  if (xTaskCreatePinnedToCore(battery_task,
                              "battery_svc",
                              TASK_STACK,
                              NULL,
                              SYS_PRIO_BACKGROUND,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "task create failed");
    vSemaphoreDelete(s_mtx);
    s_mtx = NULL;
    return;
  }

  s_started = true;
  ESP_LOGI(TAG, "battery service started (soc=%d%%, charging=%d)", s_snap.soc, s_snap.charging);
}

bool battery_service_get(battery_snapshot_t *out) {
  if (out == NULL || s_mtx == NULL)
    return false;

  bool valid = false;
  if (xSemaphoreTake(s_mtx, pdMS_TO_TICKS(50)) == pdTRUE) {
    *out = s_snap;
    if (esp_timer_get_time() - s_sampled_at_us > BATTERY_SAMPLE_MAX_AGE_US) {
      out->valid = false;
      out->soc = -1;
      out->charging = false;
    }
    valid = out->valid;
    xSemaphoreGive(s_mtx);
  }
  return valid;
}

int battery_service_soc(void) {
  battery_snapshot_t s;
  return battery_service_get(&s) ? s.soc : -1;
}

bool battery_service_is_low(void) {
  battery_snapshot_t s;
  return battery_service_get(&s) ? s.low : false;
}
