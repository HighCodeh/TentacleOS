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

// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

#include "bq25896.h"
#include "husb320.h"
#include "bq27220.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "i2c_init.h"
#include "pin_def.h"
#include "power_profile.h"
#include "battery_ntc.h"

#define I2C_TIMEOUT_MS          100
#define DRIVER_LOCK_MS          300
#define POWER_OFF_LOCK_MS       5000
#define I2C_FAIL_RECOVER        3
#define BATTERY_MIN_MV          3200
#define BATTERY_MAX_MV          4200
#define BQ25896_EXPECTED_PN     0
#define ADC_POLL_MS             20
#define ADC_DEADLINE_US         1200000
#define BATTERY_ADC_BASE_MV     2304U
#define BATTERY_ADC_STEP_MV     20U
#define BATTERY_ADC_MASK        0x7F
#define USB_INPUT_TIMEOUT_MS    15
#define USB_INPUT_BASE_MA       100
#define USB_INPUT_STEP_MA       50
#define USB_INPUT_FALLBACK_CODE ((BQ25896_USB_FALLBACK_MA - USB_INPUT_BASE_MA) / USB_INPUT_STEP_MA)

enum {
  REG00_INPUT = 0x00,
  REG01_VINDPM_OFFSET = 0x01,
  REG02_ADC_CONTROL = 0x02,
  REG03_POWER_CONTROL = 0x03,
  REG04_CHARGE_CURRENT = 0x04,
  REG05_PRE_TERM_CURRENT = 0x05,
  REG06_CHARGE_VOLTAGE = 0x06,
  REG07_TIMER_CONTROL = 0x07,
  REG08_THERMAL_IR = 0x08,
  REG09_MISC_CONTROL = 0x09,
  REG0A_BOOST_CONTROL = 0x0A,
  REG0B_STATUS = 0x0B,
  REG0C_FAULT = 0x0C,
  REG0D_VINDPM = 0x0D,
  REG0E_BATTERY_ADC = 0x0E,
  REG0F_SYSTEM_ADC = 0x0F,
  REG10_TS_ADC = 0x10,
  REG11_VBUS_ADC = 0x11,
  REG12_CHARGE_ADC = 0x12,
  REG13_DPM_STATUS = 0x13,
  REG14_PART_INFO = 0x14,
};

#define REG00_EN_HIZ           0x80
#define REG00_EN_ILIM          0x40
#define REG00_IINLIM_MASK      0x3F
#define REG02_CONV_START       0x80
#define REG02_CONV_RATE        0x40
#define REG02_ICO_EN           0x10
#define REG03_OTG_CONFIG       0x20
#define REG03_CHG_CONFIG       0x10
#define REG03_SYS_MIN_MASK     0x0E
#define REG03_SYS_MIN_3200     0x04
#define REG04_ICHG_MASK        0x7F
#define REG06_VREG_MASK        0xFC
#define REG07_WATCHDOG_MASK    0x30
#define REG07_JEITA_ISET       0x01
#define REG09_FORCE_ICO        0x80
#define REG09_BATFET_DIS       0x20
#define REG09_BATFET_DLY       0x08
#define REG09_BATFET_RST_EN    0x04
#define REG0A_BOOSTV_MASK      0xF0
#define REG0A_BOOST_LIM_MASK   0x07
#define REG0B_VBUS_STAT_MASK   0xE0
#define REG0B_CHARGE_STAT_MASK 0x18
#define REG0B_POWER_GOOD       0x04
#define REG0B_VSYS_STAT        0x01
#define REG0E_THERM_STAT       0x80
#define REG11_VBUS_GOOD        0x80
#define REG13_VDPM_STAT        0x80
#define REG13_IDPM_STAT        0x40
#define REG13_IDPM_LIM_MASK    0x3F
#define REG14_REG_RESET        0x80
#define REG14_ICO_OPTIMIZED    0x40
#define REG14_PART_NUMBER_MASK 0x38
#define REG14_REVISION_MASK    0x03

#define FAULT_WATCHDOG    0x80
#define FAULT_BOOST       0x40
#define FAULT_CHARGE_MASK 0x30
#define FAULT_BATTERY_OVP 0x08
#define FAULT_NTC_MASK    0x07

/* Flipper's stable OTG target: 5.062 V, 1.4 A. */
#define OTG_DEFAULT_VOLTAGE_CODE 8
#define OTG_DEFAULT_CURRENT_CODE 3
/* Use 2.15 A for 30 ms, then restore the requested limit. */
#define OTG_START_CURRENT_CODE 6

static const char *TAG = "BQ25896";
static const uint16_t s_boost_current_ma[8] = {500, 750, 1200, 1400, 1650, 1875, 2150, 2150};

static i2c_master_dev_handle_t s_dev = NULL;
static SemaphoreHandle_t s_lock = NULL;
#ifdef CONFIG_HIGHBOY_BOARD_V203
static SemaphoreHandle_t s_input_lock;
static SemaphoreHandle_t s_adc_lock;
static bool s_is_input_isolated;
static bool s_has_external_input_hiz;
#endif
static bool s_present = false;
static bool s_is_recovery_required; // guarded by s_lock; reinitialization does not clear it
static uint32_t s_i2c_fail_streak = 0;
static uint32_t s_i2c_error_count = 0;
static uint8_t s_otg_voltage_code = OTG_DEFAULT_VOLTAGE_CODE;
static uint8_t s_otg_current_code = OTG_DEFAULT_CURRENT_CODE;
static portMUX_TYPE s_host_diagnostic_lock = portMUX_INITIALIZER_UNLOCKED;
static bq25896_host_diagnostic_t s_host_diagnostic;
static uint32_t s_host_diagnostic_sequence;
static void publish_host_diagnostic(bq25896_host_diagnostic_t *diagnostic, bool is_start);
static esp_err_t pack_boot_unlocked(void);

static esp_err_t ensure_lock(void) {
  if (s_lock == NULL) {
    s_lock = xSemaphoreCreateMutex();
  }
  return s_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t lock_driver(void) {
  esp_err_t ret = ensure_lock();
  if (ret != ESP_OK) {
    return ret;
  }
  return xSemaphoreTake(s_lock, pdMS_TO_TICKS(DRIVER_LOCK_MS)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static void unlock_driver(void) {
  xSemaphoreGive(s_lock);
}

static void note_i2c_result(esp_err_t ret) {
  if (ret == ESP_OK) {
    s_i2c_fail_streak = 0;
    return;
  }

  s_i2c_error_count++;
  if (++s_i2c_fail_streak >= I2C_FAIL_RECOVER) {
    s_i2c_fail_streak = 0;
    (void)i2c_bus_recover();
  }
}

static esp_err_t read_reg_unlocked(uint8_t reg, uint8_t *value) {
  if (s_dev == NULL || value == NULL) {
    return ESP_ERR_INVALID_STATE;
  }
  esp_err_t ret = i2c_master_transmit_receive(s_dev, &reg, 1, value, 1, I2C_TIMEOUT_MS);
  note_i2c_result(ret);
  return ret;
}

static esp_err_t write_reg_unlocked(uint8_t reg, uint8_t value) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  /* Only conversion control is permitted. Charge, boost, watchdog and all
   * other REG02 bits remain unchanged on this board revision. */
  if (reg != REG02_ADC_CONTROL)
    return ESP_ERR_NOT_SUPPORTED;
  uint8_t current = 0;
  esp_err_t checked = read_reg_unlocked(reg, &current);
  if (checked != ESP_OK)
    return checked;
  if ((current ^ value) & (uint8_t)~(REG02_CONV_START | REG02_CONV_RATE)) {
    return ESP_ERR_NOT_SUPPORTED;
  }
#endif
  if (s_dev == NULL) {
    return ESP_ERR_INVALID_STATE;
  }
  uint8_t packet[2] = {reg, value};
  esp_err_t ret = i2c_master_transmit(s_dev, packet, sizeof(packet), I2C_TIMEOUT_MS);
  note_i2c_result(ret);
  return ret;
}

/* TI section 9.2.8: one-shot completion is CONV_START clearing, not the
 * contents of the ADC result registers. Do not decode reset defaults as volts.
 * The ADC mutex serializes conversion + result capture. Release the register
 * mutex between polls so USB source downgrades do not wait for conversion. */
static esp_err_t convert_once_unlocked(bool *out_is_locked) {
  uint8_t control = 0;
  esp_err_t err = read_reg_unlocked(REG02_ADC_CONTROL, &control);
  if (err != ESP_OK)
    return err;
  /* Stop any previously retained continuous conversion first. */
  control &= (uint8_t)~(REG02_CONV_START | REG02_CONV_RATE);
  err = write_reg_unlocked(REG02_ADC_CONTROL, control);
  if (err == ESP_OK) {
    err = write_reg_unlocked(REG02_ADC_CONTROL, control | REG02_CONV_START);
  }
  if (err != ESP_OK)
    return err;
  err = read_reg_unlocked(REG02_ADC_CONTROL, &control);
  if (err != ESP_OK)
    return err;
  if (!(control & REG02_CONV_START) || (control & REG02_CONV_RATE)) {
    return ESP_ERR_INVALID_RESPONSE;
  }
  int64_t deadline = esp_timer_get_time() + ADC_DEADLINE_US;
  while (esp_timer_get_time() < deadline) {
    unlock_driver();
    *out_is_locked = false;
    vTaskDelay(pdMS_TO_TICKS(ADC_POLL_MS));
    err = lock_driver();
    if (err != ESP_OK)
      return err;
    *out_is_locked = true;
    err = read_reg_unlocked(REG02_ADC_CONTROL, &control);
    if (err != ESP_OK)
      return err;
    if (control & REG02_CONV_RATE)
      return ESP_ERR_INVALID_RESPONSE;
    if (!(control & REG02_CONV_START))
      return ESP_OK;
  }
  return ESP_ERR_TIMEOUT;
}

static esp_err_t update_reg_unlocked(uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t current = 0;
  esp_err_t ret = read_reg_unlocked(reg, &current);
  if (ret != ESP_OK) {
    return ret;
  }
  uint8_t updated = (current & (uint8_t)~mask) | (value & mask);
  return updated == current ? ESP_OK : write_reg_unlocked(reg, updated);
}

static esp_err_t configure_otg_pin_low(void) {
  gpio_config_t cfg = {
      .pin_bit_mask = 1ULL << GPIO_CHARGER_OTG_PIN,
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_ENABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  esp_err_t ret = gpio_config(&cfg);
  if (ret == ESP_OK) {
    ret = gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
  }
  return ret;
}

static esp_err_t apply_runtime_config_unlocked(void) {
  esp_err_t ret;

  /* Start a conversion and select continuous mode. CONV_START is a command
   * bit: hardware clears it after the first conversion, while CONV_RATE stays
   * set for subsequent one-second conversions. */
  ret = update_reg_unlocked(
      REG02_ADC_CONTROL, REG02_CONV_START | REG02_CONV_RATE, REG02_CONV_START | REG02_CONV_RATE);
  if (ret != ESP_OK) {
    return ret;
  }

  /* OTG off at boot; 3.2 V keeps ADC useful down to the product's empty
   * threshold. */
  ret = update_reg_unlocked(
      REG03_POWER_CONTROL, REG03_OTG_CONFIG | REG03_SYS_MIN_MASK, REG03_SYS_MIN_3200);
  if (ret != ESP_OK) {
    return ret;
  }

  /* Disable only the I2C watchdog; retain the safety timer and conservative
   * JEITA 20%. */
  ret = update_reg_unlocked(
      REG07_TIMER_CONTROL, REG07_WATCHDOG_MASK | REG07_JEITA_ISET, REG07_JEITA_ISET);
  if (ret != ESP_OK) {
    return ret;
  }

  /* Known OTG profile, matching Flipper Zero: 5.062 V / 1.4 A. */
  s_otg_voltage_code = OTG_DEFAULT_VOLTAGE_CODE;
  s_otg_current_code = OTG_DEFAULT_CURRENT_CODE;
  ret = update_reg_unlocked(REG0A_BOOST_CONTROL,
                            REG0A_BOOSTV_MASK | REG0A_BOOST_LIM_MASK,
                            (uint8_t)(s_otg_voltage_code << 4) | s_otg_current_code);
  return ret;
}

static esp_err_t read_all_unlocked(uint8_t regs[BQ25896_REGISTER_COUNT], uint8_t *fault_latched) {
  for (uint8_t reg = 0; reg < BQ25896_REGISTER_COUNT; reg++) {
    esp_err_t ret;
    if (reg == REG0C_FAULT) {
      /* TI requires consecutive reads: first is latched history, second is
       * live. */
      ret = read_reg_unlocked(reg, fault_latched);
      if (ret == ESP_OK) {
        ret = read_reg_unlocked(reg, &regs[reg]);
      }
    } else {
      ret = read_reg_unlocked(reg, &regs[reg]);
    }
    if (ret != ESP_OK) {
      return ret;
    }
  }
  return ESP_OK;
}

static uint16_t decode_boost_current(uint8_t code) {
  return s_boost_current_ma[code & REG0A_BOOST_LIM_MASK];
}

esp_err_t bq25896_init(void) {
  esp_err_t ret = lock_driver();
  if (ret != ESP_OK) {
    return ret;
  }
  if (s_present) {
    unlock_driver();
    return ESP_OK;
  }

  ret = configure_otg_pin_low();
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "OTG GPIO init failed: %s", esp_err_to_name(ret));
    unlock_driver();
    return ret;
  }

  if (s_dev == NULL) {
    i2c_master_bus_handle_t bus = i2c_get_bus();
    if (bus == NULL) {
      unlock_driver();
      return ESP_ERR_INVALID_STATE;
    }
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BQ25896_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    ret = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (ret != ESP_OK) {
      s_present = false;
      unlock_driver();
      ESP_LOGE(TAG, "add_device failed: %s", esp_err_to_name(ret));
      return ret;
    }
  }

  uint8_t part = 0;
  ret = read_reg_unlocked(REG14_PART_INFO, &part);
  if (ret != ESP_OK) {
    s_present = false;
    unlock_driver();
    ESP_LOGE(TAG, "U4 did not answer at 0x%02X: %s", BQ25896_I2C_ADDR, esp_err_to_name(ret));
    return ret;
  }

  uint8_t pn = (part & REG14_PART_NUMBER_MASK) >> 3;
  if (pn != BQ25896_EXPECTED_PN) {
    s_present = false;
    unlock_driver();
    ESP_LOGE(TAG, "unexpected BQ2589x PN=%u (REG14=0x%02X)", pn, part);
    return ESP_ERR_NOT_FOUND;
  }

#ifdef CONFIG_HIGHBOY_BOARD_V203
  if (s_input_lock == NULL)
    s_input_lock = xSemaphoreCreateMutex();
  if (s_input_lock == NULL) {
    ESP_LOGE(TAG, "USB input lock allocation failed");
    unlock_driver();
    return ESP_ERR_NO_MEM;
  }
  if (s_adc_lock == NULL)
    s_adc_lock = xSemaphoreCreateMutex();
  if (s_adc_lock == NULL) {
    ESP_LOGE(TAG, "ADC lock allocation failed");
    unlock_driver();
    return ESP_ERR_NO_MEM;
  }
  ret = pack_boot_unlocked();
  s_present = ret == ESP_OK;
  unlock_driver();
  ESP_LOGW(
      TAG, "V2.03 pack boot: charge OFF, <=384mA/4176mV, HIZ cleared: %s", esp_err_to_name(ret));
  return ret;
#endif

  /* Like Flipper, reset retained charger state after an MCU-only reboot. */
  ret = write_reg_unlocked(REG14_PART_INFO, REG14_REG_RESET);
  if (ret == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(2));
    ret = apply_runtime_config_unlocked();
  }

  if (ret == ESP_OK) {
    uint8_t verify_adc = 0;
    uint8_t verify_timer = 0;
    ret = read_reg_unlocked(REG02_ADC_CONTROL, &verify_adc);
    if (ret == ESP_OK) {
      ret = read_reg_unlocked(REG07_TIMER_CONTROL, &verify_timer);
    }
    if (ret == ESP_OK &&
        ((verify_adc & REG02_CONV_RATE) == 0 || (verify_timer & REG07_WATCHDOG_MASK) != 0)) {
      ret = ESP_ERR_INVALID_RESPONSE;
    }
  }

  s_present = ret == ESP_OK;
  unlock_driver();

  if (ret == ESP_OK) {
    ESP_LOGI(TAG,
             "BQ25896 PN=%u rev=%u ready: ADC continuous, SYS_MIN=3.2V, "
             "watchdog off, OTG 5.062V/1.4A",
             pn,
             part & REG14_REVISION_MASK);
  } else {
    ESP_LOGE(TAG, "initialization failed: %s", esp_err_to_name(ret));
  }
  return ret;
}

bool bq25896_is_present(void) {
  return s_present;
}

esp_err_t bq25896_reapply_runtime_config(void) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  return ESP_ERR_NOT_SUPPORTED;
#else
  esp_err_t ret = configure_otg_pin_low();
  if (ret != ESP_OK) {
    return ret;
  }
  ret = lock_driver();
  if (ret == ESP_OK) {
    ret = apply_runtime_config_unlocked();
    unlock_driver();
  }
  return ret;
#endif
}

esp_err_t bq25896_read_register(uint8_t reg, uint8_t *value) {
  if (reg >= BQ25896_REGISTER_COUNT || value == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = read_reg_unlocked(reg, value);
    unlock_driver();
  }
  return ret;
}

esp_err_t bq25896_dump_registers(uint8_t regs[BQ25896_REGISTER_COUNT]) {
  if (regs == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  uint8_t latched = 0;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = read_all_unlocked(regs, &latched);
    unlock_driver();
  }
  return ret;
}

#define PACK_604858_CURRENT_CODE 6U
#define PACK_604858_VOLTAGE_CODE 21U
#define PACK_604858_MAX_MV       4200U
#define PACK_604858_TS_MIN       50000U
#define PACK_604858_TS_MAX       65000U
#define REG05_TERM_MASK          0x0F
#define REG07_EN_TERM            0x80
#define REG07_EN_TIMER           0x08

/* Checked masked writes for dedicated charge and shutdown operations. */
static esp_err_t pack_write_unlocked(uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t current = 0, checked = 0;
  esp_err_t result = read_reg_unlocked(reg, &current);
  if (result != ESP_OK)
    return result;
  uint8_t updated = (current & (uint8_t)~mask) | (value & mask);
  if (current == updated)
    return ESP_OK;
  uint8_t packet[] = {reg, updated};
  result = i2c_master_transmit(s_dev, packet, sizeof(packet), I2C_TIMEOUT_MS);
  note_i2c_result(result);
  if (result == ESP_OK)
    result = read_reg_unlocked(reg, &checked);
  if (result == ESP_OK && ((updated ^ checked) & mask))
    result = ESP_ERR_INVALID_RESPONSE;
  return result;
}

static esp_err_t pack_limits_unlocked(const uint8_t *regs, power_profile_charge_t profile) {
  if ((regs[REG07_TIMER_CONTROL] & (REG07_EN_TERM | REG07_EN_TIMER)) !=
      (REG07_EN_TERM | REG07_EN_TIMER))
    return ESP_ERR_INVALID_STATE;
  if (regs[REG03_POWER_CONTROL] & REG03_OTG_CONFIG)
    return ESP_ERR_INVALID_STATE;
  uint8_t current_code = regs[REG04_CHARGE_CURRENT] & REG04_ICHG_MASK;
  uint8_t voltage_code = (regs[REG06_CHARGE_VOLTAGE] & REG06_VREG_MASK) >> 2;
  uint8_t ceiling = power_profile_current_ceiling_ma(profile) / POWER_PROFILE_BQ_CURRENT_STEP_MA;
  if (current_code > ceiling)
    current_code = ceiling;
  if (voltage_code > PACK_604858_VOLTAGE_CODE)
    voltage_code = PACK_604858_VOLTAGE_CODE;
  /* A watchdog expiry would undo these limits. Keep the charge safety timer. */
  esp_err_t result = pack_write_unlocked(REG07_TIMER_CONTROL, REG07_WATCHDOG_MASK, 0);
  if (result == ESP_OK)
    result = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  if (result == ESP_OK)
    result = pack_write_unlocked(REG04_CHARGE_CURRENT, REG04_ICHG_MASK, current_code);
  if (result == ESP_OK)
    result = pack_write_unlocked(REG06_CHARGE_VOLTAGE, REG06_VREG_MASK, voltage_code << 2);
  if (result == ESP_OK)
    result = pack_write_unlocked(REG05_PRE_TERM_CURRENT, REG05_TERM_MASK, 0);
  if (result == ESP_OK) {
    uint8_t fault = 0;
    result = read_reg_unlocked(REG0C_FAULT, &fault);
    if (result == ESP_OK)
      result = read_reg_unlocked(REG0C_FAULT, &fault);
    if (result == ESP_OK && fault)
      result = ESP_ERR_INVALID_STATE;
  }
  if (result == ESP_OK) {
    result = pack_write_unlocked(
        REG03_POWER_CONTROL, REG03_CHG_CONFIG, regs[REG03_POWER_CONTROL] & REG03_CHG_CONFIG);
  }
  if (result != ESP_OK) {
    esp_err_t stopped = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
    if (stopped != ESP_OK)
      ESP_LOGE(TAG, "Pack profile failed and charge stop unconfirmed");
  }
  return result;
}

static esp_err_t limit_charge_profile(power_profile_charge_t profile) {
#ifndef CONFIG_HIGHBOY_BOARD_V203
  (void)profile;
  return ESP_ERR_NOT_SUPPORTED;
#else
  uint16_t minimum_mv = power_profile_charge_min_mv(profile);
  if (minimum_mv == 0)
    return ESP_ERR_INVALID_ARG;
  bq25896_telem_t telemetry;
  esp_err_t result = bq25896_read_telemetry(&telemetry);
  if (result != ESP_OK)
    return result;
  if (!telemetry.adc_valid || !telemetry.power_good || telemetry.fault_live ||
      telemetry.is_recovery_required || telemetry.vbat_mv < minimum_mv ||
      telemetry.vbat_mv > PACK_604858_MAX_MV || telemetry.ts_milli_pct < PACK_604858_TS_MIN ||
      telemetry.ts_milli_pct > PACK_604858_TS_MAX)
    return ESP_ERR_INVALID_STATE;
  result = lock_driver();
  if (result != ESP_OK)
    return result;
  uint8_t regs[BQ25896_REGISTER_COUNT], latched;
  result = read_all_unlocked(regs, &latched);
  if (result == ESP_OK)
    result = pack_limits_unlocked(regs, profile);
  unlock_driver();
  ESP_LOGW(TAG,
           "604858 charge limits: <=%umA, <=4176mV, termination64mA; board TS is not cell "
           "temperature: %s",
           power_profile_current_ceiling_ma(profile),
           esp_err_to_name(result));
  return result;
#endif
}

esp_err_t bq25896_limit_confirmed_604858(void) {
  return limit_charge_profile(POWER_PROFILE_CHARGE_604858);
}

#define PACK_RESTORE_SYS_MIN_3500 0x0AU
#define PACK_RESTORE_PRE_TERM     0x10U
#define PACK_RESTORE_VBATLOWV     0x02U
#define PACK_RESTORE_TIMER        0x8DU
#define PACK_RESTORE_VINDPM_4500  0x93U
#define PACK_RESTORE_BYTE_MASK    0xFFU

esp_err_t bq25896_restore_confirmed_604858(void) {
#ifndef CONFIG_HIGHBOY_BOARD_V203
  return ESP_ERR_NOT_SUPPORTED;
#else
  bq25896_telem_t sample;
  esp_err_t result = bq25896_read_telemetry(&sample);
  if (result != ESP_OK)
    return result;
  if (!sample.adc_valid || !sample.power_good || sample.fault_live ||
      sample.part_number != BQ25896_EXPECTED_PN || sample.otg_enabled ||
      sample.is_recovery_required || sample.vbat_mv <= POWER_PROFILE_CUTOFF_MV ||
      sample.vbat_mv > PACK_604858_MAX_MV || sample.ts_milli_pct < PACK_604858_TS_MIN ||
      sample.ts_milli_pct > PACK_604858_TS_MAX)
    return ESP_ERR_INVALID_STATE;
  result = lock_driver();
  if (result != ESP_OK)
    return result;
  uint8_t power = 0;
  result = read_reg_unlocked(REG03_POWER_CONTROL, &power);
  if (result == ESP_OK && (power & REG03_OTG_CONFIG))
    result = ESP_ERR_INVALID_STATE;
  if (result == ESP_OK)
    result = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  if (result == ESP_OK)
    result = pack_write_unlocked(REG07_TIMER_CONTROL, REG07_WATCHDOG_MASK, 0);
  /* No REG_RST: factory defaults could enable charging before limits are restored. */
  const uint8_t settings[][3] = {
      {REG04_CHARGE_CURRENT, REG04_ICHG_MASK, PACK_604858_CURRENT_CODE},
      {REG05_PRE_TERM_CURRENT, PACK_RESTORE_BYTE_MASK, PACK_RESTORE_PRE_TERM},
      {REG06_CHARGE_VOLTAGE,
       PACK_RESTORE_BYTE_MASK,
       (PACK_604858_VOLTAGE_CODE << 2) | PACK_RESTORE_VBATLOWV},
      {REG07_TIMER_CONTROL, PACK_RESTORE_BYTE_MASK, PACK_RESTORE_TIMER},
      {REG03_POWER_CONTROL, REG03_SYS_MIN_MASK, PACK_RESTORE_SYS_MIN_3500},
      {REG0D_VINDPM, PACK_RESTORE_BYTE_MASK, PACK_RESTORE_VINDPM_4500},
  };
  for (size_t i = 0; result == ESP_OK && i < sizeof(settings) / sizeof(settings[0]); ++i)
    result = pack_write_unlocked(settings[i][0], settings[i][1], settings[i][2]);
  if (result != ESP_OK) {
    esp_err_t stopped = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
    if (stopped != ESP_OK)
      ESP_LOGE(
          TAG, "Profile restore failed; charge stop unconfirmed: %s", esp_err_to_name(stopped));
  }
  unlock_driver();
  if (result == ESP_OK) {
    result = bq25896_read_telemetry(&sample);
    if (result == ESP_OK &&
        (!sample.adc_valid || !sample.power_good || sample.fault_live || sample.charge_enabled ||
         sample.otg_enabled || sample.is_recovery_required ||
         sample.vbat_mv <= POWER_PROFILE_CUTOFF_MV || sample.vbat_mv > PACK_604858_MAX_MV ||
         sample.ts_milli_pct < PACK_604858_TS_MIN || sample.ts_milli_pct > PACK_604858_TS_MAX ||
         sample.charge_current_limit_ma != 384 || sample.charge_voltage_limit_mv != 4176))
      result = ESP_ERR_INVALID_STATE;
  }
  return result;
#endif
}

esp_err_t bq25896_prepare_charge_input(bool *out_changed) {
  if (out_changed == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_changed = false;
#ifndef CONFIG_HIGHBOY_BOARD_V203
  return ESP_ERR_NOT_SUPPORTED;
#else
  esp_err_t result = lock_driver();
  if (result != ESP_OK)
    return result;
  uint8_t power = 0, status = 0, limit = 0;
  if (!s_present || husb320_host_mode()) {
    result = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  result = read_reg_unlocked(REG03_POWER_CONTROL, &power);
  if (result == ESP_OK)
    result = read_reg_unlocked(REG0B_STATUS, &status);
  if (result != ESP_OK)
    goto cleanup;
  if ((power & REG03_OTG_CONFIG) || !(status & REG0B_POWER_GOOD)) {
    result = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  result = read_reg_unlocked(REG0D_VINDPM, &limit);
  if (result == ESP_OK && limit != PACK_RESTORE_VINDPM_4500) {
    // The board uses 5 V USB; retained/relative thresholds can otherwise starve charging.
    result = pack_write_unlocked(REG0D_VINDPM, PACK_RESTORE_BYTE_MASK, PACK_RESTORE_VINDPM_4500);
    if (result == ESP_OK)
      *out_changed = true;
  }
cleanup:
  unlock_driver();
  return result;
#endif
}

esp_err_t bq25896_stop_charge(void) {
  esp_err_t result = lock_driver();
  if (result != ESP_OK)
    return result;
  result = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  esp_err_t watchdog = pack_write_unlocked(REG07_TIMER_CONTROL, REG07_WATCHDOG_MASK, 0);
  if (result == ESP_OK)
    result = watchdog;
  unlock_driver();
  return result;
}

static esp_err_t pack_boot_unlocked(void) {
  uint8_t regs[BQ25896_REGISTER_COUNT], latched;
  esp_err_t result =
      pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG | REG03_OTG_CONFIG, 0);
  if (result == ESP_OK)
    result = read_all_unlocked(regs, &latched);
  if (result == ESP_OK)
    result = pack_limits_unlocked(regs, POWER_PROFILE_CHARGE_GUARDED);
  /* Keep USB input available when the guarded charge service starts. */
  esp_err_t restored = pack_write_unlocked(REG00_INPUT,
                                           REG00_EN_HIZ | REG00_EN_ILIM | REG00_IINLIM_MASK,
                                           REG00_EN_ILIM | USB_INPUT_FALLBACK_CODE);
  if (result == ESP_OK)
    result = restored;
  if (result != ESP_OK)
    (void)pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  return result;
}

static bool pack_sample_usable(const bq25896_telem_t *sample, power_profile_charge_t profile) {
  uint16_t minimum_mv = power_profile_charge_min_mv(profile);
  return sample->adc_valid && sample->power_good && !sample->fault_live &&
         !sample->is_recovery_required && minimum_mv != 0 && sample->vbat_mv >= minimum_mv &&
         sample->vbat_mv <= PACK_604858_MAX_MV && sample->ts_milli_pct >= PACK_604858_TS_MIN &&
         sample->ts_milli_pct <= PACK_604858_TS_MAX &&
         sample->charge_current_limit_ma <= power_profile_current_ceiling_ma(profile) &&
         sample->charge_voltage_limit_mv <= 4176 &&
         sample->ichg_ma <= power_profile_current_adc_max_ma(profile) && !sample->otg_enabled;
}
esp_err_t bq25896_read_telemetry(bq25896_telem_t *out) {
  if (out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  memset(out, 0, sizeof(*out));
  uint8_t regs[BQ25896_REGISTER_COUNT] = {0};
  uint8_t fault_latched = 0;
  bool is_recovery_required = false;
#ifdef CONFIG_HIGHBOY_BOARD_V203
  bool adc_completed = false;
  if (s_adc_lock == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_adc_lock, pdMS_TO_TICKS(DRIVER_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
#endif
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
    bool is_locked = true;
    ret = convert_once_unlocked(&is_locked);
    if (!is_locked) {
      xSemaphoreGive(s_adc_lock);
      return ret;
    }
    adc_completed = ret == ESP_OK;
    /* Digital source/fault registers remain useful when battery-only ADC cannot run. */
    if (ret == ESP_ERR_TIMEOUT || ret == ESP_ERR_INVALID_RESPONSE)
      ret = ESP_OK;
#endif
    if (ret == ESP_OK)
      ret = read_all_unlocked(regs, &fault_latched);
#ifdef CONFIG_HIGHBOY_BOARD_V203
    if (ret == ESP_OK && adc_completed && !(regs[REG0C_FAULT] & FAULT_WATCHDOG)) {
      uint16_t voltage_mv =
          BATTERY_ADC_BASE_MV + (regs[REG0E_BATTERY_ADC] & BATTERY_ADC_MASK) * BATTERY_ADC_STEP_MV;
      /* A voltage rebound cannot stand in for the unsupported 20 mA recovery. */
      if (voltage_mv > BATTERY_ADC_BASE_MV && voltage_mv <= POWER_PROFILE_CUTOFF_MV)
        s_is_recovery_required = true;
    }
    is_recovery_required = s_is_recovery_required;
#endif
    unlock_driver();
  }
#ifdef CONFIG_HIGHBOY_BOARD_V203
  xSemaphoreGive(s_adc_lock);
#endif
  if (ret != ESP_OK) {
    return ret;
  }

  memset(out, 0, sizeof(*out));
  const uint8_t status = regs[REG0B_STATUS];
  const uint8_t fault_live = regs[REG0C_FAULT];
  const uint8_t fault_for_state = fault_live != 0 ? fault_live : fault_latched;
  const uint8_t vbus_code = (status & REG0B_VBUS_STAT_MASK) >> 5;
  const uint8_t charge_code = (status & REG0B_CHARGE_STAT_MASK) >> 3;

  out->vbat_mv = BATTERY_ADC_BASE_MV +
                 (uint16_t)(regs[REG0E_BATTERY_ADC] & BATTERY_ADC_MASK) * BATTERY_ADC_STEP_MV;
  out->is_recovery_required = is_recovery_required;
  out->vsys_mv = 2304 + (uint16_t)(regs[REG0F_SYSTEM_ADC] & 0x7F) * 20;
  out->vbus_good = (regs[REG11_VBUS_ADC] & REG11_VBUS_GOOD) != 0;
  out->vbus_mv = out->vbus_good ? 2600 + (uint16_t)(regs[REG11_VBUS_ADC] & 0x7F) * 100 : 0;
  out->ichg_ma = (uint16_t)(regs[REG12_CHARGE_ADC] & 0x7F) * 50;
  out->ts_milli_pct = 21000 + (uint32_t)(regs[REG10_TS_ADC] & 0x7F) * 465;
#ifdef CONFIG_HIGHBOY_BOARD_V203
  out->temperature_valid =
      adc_completed && battery_ntc_estimate(out->ts_milli_pct, &out->temperature_decic);
#else
  out->temperature_decic = (int16_t)((71000 - (int32_t)out->ts_milli_pct) / 60);
  out->temperature_valid = true;
#endif

  out->input_current_limit_ma = 100 + (uint16_t)(regs[REG00_INPUT] & REG00_IINLIM_MASK) * 50;
  out->effective_input_limit_ma =
      (regs[REG02_ADC_CONTROL] & REG02_ICO_EN)
          ? 100 + (uint16_t)(regs[REG13_DPM_STATUS] & REG13_IDPM_LIM_MASK) * 50
          : out->input_current_limit_ma;
  uint16_t charge_limit = (uint16_t)(regs[REG04_CHARGE_CURRENT] & REG04_ICHG_MASK) * 64;
  out->charge_current_limit_ma = charge_limit > 3008 ? 3008 : charge_limit;
  out->precharge_current_limit_ma =
      64 + (uint16_t)((regs[REG05_PRE_TERM_CURRENT] >> 4) & 0x0F) * 64;
  out->termination_current_limit_ma = 64 + (uint16_t)(regs[REG05_PRE_TERM_CURRENT] & 0x0F) * 64;
  out->charge_voltage_limit_mv =
      3840 + (uint16_t)((regs[REG06_CHARGE_VOLTAGE] & REG06_VREG_MASK) >> 2) * 16;
  out->input_voltage_limit_mv = 2600 + (uint16_t)(regs[REG0D_VINDPM] & 0x7F) * 100;
  out->boost_voltage_mv =
      4550 + (uint16_t)((regs[REG0A_BOOST_CONTROL] & REG0A_BOOSTV_MASK) >> 4) * 64;
  out->boost_current_limit_ma = decode_boost_current(regs[REG0A_BOOST_CONTROL]);
  out->system_min_voltage_mv =
      3000 + (uint16_t)((regs[REG03_POWER_CONTROL] & REG03_SYS_MIN_MASK) >> 1) * 100;

  out->raw_status = status;
  out->raw_adc_control = regs[REG02_ADC_CONTROL];
  out->raw_power_control = regs[REG03_POWER_CONTROL];
  out->raw_boost_control = regs[REG0A_BOOST_CONTROL];
  out->fault_latched = fault_latched;
  out->fault_live = fault_live;
  out->fault = fault_latched | fault_live;
  out->raw_part_info = regs[REG14_PART_INFO];
  out->part_number = (regs[REG14_PART_INFO] & REG14_PART_NUMBER_MASK) >> 3;
  out->device_revision = regs[REG14_PART_INFO] & REG14_REVISION_MASK;
  out->soc = (uint8_t)bq25896_get_battery_percentage(out->vbat_mv);
  out->vbus = (bq25896_vbus_status_t)vbus_code;
  out->chg = (bq25896_charge_status_t)charge_code;
  out->charge_fault = (bq25896_charge_fault_t)((fault_for_state & FAULT_CHARGE_MASK) >> 4);
  out->ntc_state = (bq25896_ntc_state_t)(fault_for_state & FAULT_NTC_MASK);

  out->charging =
      charge_code == CHARGE_STATUS_PRECHARGE || charge_code == CHARGE_STATUS_FAST_CHARGE;
  out->charge_enabled = (regs[REG03_POWER_CONTROL] & REG03_CHG_CONFIG) != 0;
  out->otg_enabled = (regs[REG03_POWER_CONTROL] & REG03_OTG_CONFIG) != 0 &&
                     gpio_get_level(GPIO_CHARGER_OTG_PIN) != 0;
  out->hiz_enabled = (regs[REG00_INPUT] & REG00_EN_HIZ) != 0;
  out->power_good =
      vbus_code != VBUS_STATUS_OTG && (((status & REG0B_POWER_GOOD) != 0) || out->vbus_good);
  /* CONV_START self-clears; CONV_RATE is the persistent continuous-mode
   * indicator. */
  out->adc_continuous = (regs[REG02_ADC_CONTROL] & REG02_CONV_RATE) != 0;
#ifdef CONFIG_HIGHBOY_BOARD_V203
  /* A watchdog/reset during conversion invalidates the transaction. */
  out->adc_valid = adc_completed && (fault_live & FAULT_WATCHDOG) == 0;
  if (fault_live & FAULT_WATCHDOG)
    return ESP_ERR_INVALID_STATE;
#else
  out->adc_valid = out->adc_continuous;
#endif
  out->ico_enabled = (regs[REG02_ADC_CONTROL] & REG02_ICO_EN) != 0;
  out->ico_optimized = (regs[REG14_PART_INFO] & REG14_ICO_OPTIMIZED) != 0;
  out->thermal_regulation = (regs[REG0E_BATTERY_ADC] & REG0E_THERM_STAT) != 0;
  out->vsys_regulation = (status & REG0B_VSYS_STAT) != 0;
  out->input_current_dpm = (regs[REG13_DPM_STATUS] & REG13_IDPM_STAT) != 0;
  out->input_voltage_dpm = (regs[REG13_DPM_STATUS] & REG13_VDPM_STAT) != 0;
  out->watchdog_fault = (out->fault & FAULT_WATCHDOG) != 0;
  out->boost_fault = (out->fault & FAULT_BOOST) != 0;
  out->battery_ovp = (out->fault & FAULT_BATTERY_OVP) != 0;
  return ESP_OK;
}

bq25896_charge_status_t bq25896_get_charge_status(void) {
  uint8_t value = 0;
  if (bq25896_read_register(REG0B_STATUS, &value) != ESP_OK) {
    return CHARGE_STATUS_NOT_CHARGING;
  }
  return (bq25896_charge_status_t)((value & REG0B_CHARGE_STAT_MASK) >> 3);
}

bq25896_vbus_status_t bq25896_get_vbus_status(void) {
  uint8_t value = 0;
  if (bq25896_read_register(REG0B_STATUS, &value) != ESP_OK) {
    return VBUS_STATUS_UNKNOWN;
  }
  return (bq25896_vbus_status_t)((value & REG0B_VBUS_STAT_MASK) >> 5);
}

bool bq25896_is_charging(void) {
  bq25896_charge_status_t state = bq25896_get_charge_status();
  return state == CHARGE_STATUS_PRECHARGE || state == CHARGE_STATUS_FAST_CHARGE;
}

int bq25896_get_battery_percentage(uint16_t voltage_mv) {
  if (voltage_mv <= BATTERY_MIN_MV) {
    return 0;
  }
  if (voltage_mv >= BATTERY_MAX_MV) {
    return 100;
  }
  return ((int)voltage_mv - BATTERY_MIN_MV) * 100 / (BATTERY_MAX_MV - BATTERY_MIN_MV);
}

uint16_t bq25896_get_battery_voltage(void) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  bq25896_telem_t telemetry;
  return bq25896_read_telemetry(&telemetry) == ESP_OK ? telemetry.vbat_mv : 0;
#else
  uint8_t value = 0;
  if (bq25896_read_register(REG0E_BATTERY_ADC, &value) != ESP_OK) {
    return 0;
  }
  return 2304 + (uint16_t)(value & 0x7F) * 20;
#endif
}

uint8_t bq25896_get_fault(void) {
  uint8_t latched = 0;
  uint8_t live = 0;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = read_reg_unlocked(REG0C_FAULT, &latched);
    if (ret == ESP_OK) {
      ret = read_reg_unlocked(REG0C_FAULT, &live);
    }
    unlock_driver();
  }
  return ret == ESP_OK ? (latched | live) : 0;
}

bool bq25896_get_charge_enable(void) {
  uint8_t value = 0;
  return bq25896_read_register(REG03_POWER_CONTROL, &value) == ESP_OK &&
         (value & REG03_CHG_CONFIG) != 0;
}

esp_err_t bq25896_set_charge_enable(bool enable) {
  return bq25896_set_charge_enable_for_profile(enable, POWER_PROFILE_CHARGE_GUARDED);
}

esp_err_t bq25896_set_charge_enable_for_profile(bool enable, power_profile_charge_t profile) {
  if (power_profile_charge_min_mv(profile) == 0) {
    (void)bq25896_stop_charge();
    return ESP_ERR_INVALID_ARG;
  }
#ifdef CONFIG_HIGHBOY_BOARD_V203
  if (!enable)
    return bq25896_stop_charge();
  esp_err_t result = limit_charge_profile(profile);
  bq25896_telem_t sample;
  if (result == ESP_OK)
    result = bq25896_read_telemetry(&sample);
  if (result == ESP_OK && !pack_sample_usable(&sample, profile))
    result = ESP_ERR_INVALID_STATE;
  if (result == ESP_OK)
    result = lock_driver();
  if (result == ESP_OK) {
    uint8_t power = 0;
    result = read_reg_unlocked(REG03_POWER_CONTROL, &power);
    if (result == ESP_OK)
      result = (s_is_recovery_required || (power & REG03_OTG_CONFIG) || husb320_host_mode())
                   ? ESP_ERR_INVALID_STATE
                   : pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, REG03_CHG_CONFIG);
    unlock_driver();
  }
  if (result != ESP_OK)
    (void)bq25896_stop_charge();
  return result;
#else
  if (profile != POWER_PROFILE_CHARGE_GUARDED)
    return ESP_ERR_NOT_SUPPORTED;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = update_reg_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, enable ? REG03_CHG_CONFIG : 0);
    unlock_driver();
  }
  return ret;
#endif
}

esp_err_t bq25896_configure_lab_charge(bool enable) {
#ifndef CONFIG_HIGHBOY_BOARD_V203
  (void)enable;
  return ESP_ERR_NOT_SUPPORTED;
#else
  if (enable) {
    bq25896_telem_t sample;
    esp_err_t error = bq25896_read_telemetry(&sample);
    if (error != ESP_OK)
      return error;
    if (!pack_sample_usable(&sample, POWER_PROFILE_CHARGE_604858_LAB) ||
        !sample.charge_current_limit_ma || husb320_host_mode())
      return ESP_ERR_INVALID_STATE;
  }
  esp_err_t result = lock_driver();
  if (result != ESP_OK)
    return result;
  uint8_t regs[BQ25896_REGISTER_COUNT], latched;
  result = read_all_unlocked(regs, &latched);
  if (result == ESP_OK && enable &&
      (husb320_host_mode() || s_is_recovery_required || !(regs[REG0B_STATUS] & REG0B_POWER_GOOD) ||
       (regs[REG03_POWER_CONTROL] & REG03_OTG_CONFIG) || regs[REG0C_FAULT] ||
       (regs[REG07_TIMER_CONTROL] & (REG07_EN_TERM | REG07_EN_TIMER)) !=
           (REG07_EN_TERM | REG07_EN_TIMER)))
    result = ESP_ERR_INVALID_STATE;
  if (result == ESP_OK)
    result = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  if (result == ESP_OK)
    result = pack_write_unlocked(
        REG04_CHARGE_CURRENT,
        REG04_ICHG_MASK,
        (enable ? POWER_PROFILE_LAB_LIMIT_MA : POWER_PROFILE_STANDARD_LIMIT_MA) /
            POWER_PROFILE_BQ_CURRENT_STEP_MA);
  if (result != ESP_OK)
    (void)pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
  unlock_driver();
  return result;
#endif
}

static esp_err_t input_control_ready_unlocked(void) {
  if (s_dev == NULL || husb320_host_mode())
    return ESP_ERR_INVALID_STATE;
  uint8_t reg = REG03_POWER_CONTROL, control = 0;
  esp_err_t ret = i2c_master_transmit_receive(s_dev, &reg, 1, &control, 1, USB_INPUT_TIMEOUT_MS);
  if (ret != ESP_OK)
    return ret;
  return (control & REG03_OTG_CONFIG) ? ESP_ERR_INVALID_STATE : ESP_OK;
}

esp_err_t bq25896_set_usb_input_limit(uint16_t requested_ma, uint16_t *out_applied_ma) {
  if (out_applied_ma == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_applied_ma = 0;
  if (requested_ma != BQ25896_USB_FALLBACK_MA && requested_ma != BQ25896_USB_BOARD_MAX_MA)
    return ESP_ERR_INVALID_ARG;
#ifndef CONFIG_HIGHBOY_BOARD_V203
  return ESP_ERR_NOT_SUPPORTED;
#else
  if (!s_present || s_dev == NULL || s_input_lock == NULL || s_lock == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_input_lock, pdMS_TO_TICKS(USB_INPUT_TIMEOUT_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  // Lock order: input owner, then charger. Hold both through fallback isolation
  // so a policy iteration begun before source mode cannot write after boost starts.
  if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(USB_INPUT_TIMEOUT_MS)) != pdTRUE) {
    xSemaphoreGive(s_input_lock);
    return ESP_ERR_TIMEOUT;
  }
  esp_err_t ret = input_control_ready_unlocked();
  if (ret != ESP_OK) {
    unlock_driver();
    xSemaphoreGive(s_input_lock);
    return ret;
  }
  uint8_t reg = REG00_INPUT, current = 0, check = 0;
  ret = i2c_master_transmit_receive(s_dev, &reg, 1, &current, 1, USB_INPUT_TIMEOUT_MS);
  if (ret == ESP_OK)
    s_has_external_input_hiz = (current & REG00_EN_HIZ) && !s_is_input_isolated;
  bool has_external_hiz = s_has_external_input_hiz;
  uint8_t target = REG00_EN_ILIM | ((requested_ma - USB_INPUT_BASE_MA) / USB_INPUT_STEP_MA);
  if (has_external_hiz)
    target |= REG00_EN_HIZ;
  const uint8_t packet[] = {REG00_INPUT, target};
  if (ret == ESP_OK && current != target)
    ret = i2c_master_transmit(s_dev, packet, sizeof(packet), USB_INPUT_TIMEOUT_MS);
  if (ret == ESP_OK)
    ret = i2c_master_transmit_receive(s_dev, &reg, 1, &check, 1, USB_INPUT_TIMEOUT_MS);
  if (ret == ESP_OK && check != target)
    ret = ESP_ERR_INVALID_RESPONSE;
  if (ret == ESP_OK) {
    s_is_input_isolated = false;
    if (!(check & REG00_EN_HIZ))
      *out_applied_ma = requested_ma;
  } else {
    const uint8_t isolate[] = {REG00_INPUT, REG00_EN_HIZ | REG00_EN_ILIM | USB_INPUT_FALLBACK_CODE};
    // Even an unacknowledged write can reach silicon. Restore only our own HIZ on retry.
    s_is_input_isolated = !has_external_hiz;
    (void)i2c_master_transmit(s_dev, isolate, sizeof(isolate), USB_INPUT_TIMEOUT_MS);
  }
  unlock_driver();
  xSemaphoreGive(s_input_lock);
  return ret;
#endif
}

esp_err_t bq25896_set_input_current_limit(uint16_t requested_ma, uint16_t *actual_ma) {
  uint16_t clamped = requested_ma < 100 ? 100 : (requested_ma > 3250 ? 3250 : requested_ma);
  uint8_t code = (uint8_t)((clamped - 100) / 50);
  uint16_t actual = 100 + (uint16_t)code * 50;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = input_control_ready_unlocked();
    if (ret == ESP_OK)
      ret = update_reg_unlocked(REG00_INPUT, REG00_IINLIM_MASK, code);
    unlock_driver();
  }
  if (actual_ma != NULL) {
    *actual_ma = actual;
  }
  return ret;
}

esp_err_t bq25896_set_profile_current_limit(uint16_t requested_ma, power_profile_charge_t profile) {
  uint16_t ceiling = power_profile_current_ceiling_ma(profile);
  if (requested_ma < POWER_PROFILE_BQ_CURRENT_STEP_MA || profile < POWER_PROFILE_CHARGE_GUARDED ||
      profile >= POWER_PROFILE_CHARGE_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (requested_ma > ceiling)
    requested_ma = ceiling;
  esp_err_t result = lock_driver();
  if (result != ESP_OK)
    return result;
  result = pack_write_unlocked(
      REG04_CHARGE_CURRENT, REG04_ICHG_MASK, requested_ma / POWER_PROFILE_BQ_CURRENT_STEP_MA);
  unlock_driver();
  return result;
}

esp_err_t bq25896_set_charge_current_limit(uint16_t requested_ma, uint16_t *actual_ma) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  requested_ma = power_profile_charge_current_ma(requested_ma);
#endif
  uint16_t clamped = requested_ma > 3008 ? 3008 : requested_ma;
  uint8_t code = (uint8_t)(clamped / 64);
  uint16_t actual = (uint16_t)code * 64;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = update_reg_unlocked(REG04_CHARGE_CURRENT, REG04_ICHG_MASK, code);
    unlock_driver();
  }
  if (actual_ma != NULL) {
    *actual_ma = actual;
  }
  return ret;
}

esp_err_t bq25896_set_charge_voltage_limit(uint16_t requested_mv, uint16_t *actual_mv) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  requested_mv = power_profile_charge_voltage_mv(requested_mv);
  if (requested_mv == 0) {
    return ESP_ERR_INVALID_ARG;
  }
#endif
  /* Match Flipper's single-cell safety ceiling even though silicon allows more.
   */
  uint16_t clamped = requested_mv < 3840 ? 3840 : (requested_mv > 4208 ? 4208 : requested_mv);
  uint8_t code = (uint8_t)((clamped - 3840) / 16);
  uint16_t actual = 3840 + (uint16_t)code * 16;
  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = update_reg_unlocked(REG06_CHARGE_VOLTAGE, REG06_VREG_MASK, (uint8_t)(code << 2));
    unlock_driver();
  }
  if (actual_mv != NULL) {
    *actual_mv = actual;
  }
  return ret;
}

esp_err_t bq25896_set_otg_profile(uint16_t requested_mv,
                                  uint16_t requested_ma,
                                  uint16_t *actual_mv,
                                  uint16_t *actual_ma) {
  uint16_t voltage = requested_mv < 4550 ? 4550 : (requested_mv > 5510 ? 5510 : requested_mv);
  uint8_t voltage_code = (uint8_t)((voltage - 4550) / 64);
  uint8_t current_code = 0;
  for (uint8_t i = 1; i < 7; i++) {
    if (s_boost_current_ma[i] > requested_ma) {
      break;
    }
    current_code = i;
  }

  esp_err_t ret = lock_driver();
  if (ret == ESP_OK) {
    ret = update_reg_unlocked(REG0A_BOOST_CONTROL,
                              REG0A_BOOSTV_MASK | REG0A_BOOST_LIM_MASK,
                              (uint8_t)(voltage_code << 4) | current_code);
    if (ret == ESP_OK) {
      s_otg_voltage_code = voltage_code;
      s_otg_current_code = current_code;
    }
    unlock_driver();
  }
  if (actual_mv != NULL) {
    *actual_mv = 4550 + (uint16_t)voltage_code * 64;
  }
  if (actual_ma != NULL) {
    *actual_ma = decode_boost_current(current_code);
  }
  return ret;
}

esp_err_t bq25896_set_otg_enable(bool enable) {
#ifdef CONFIG_HIGHBOY_BOARD_V203
  if (enable) {
    return ESP_ERR_NOT_SUPPORTED;
  }
#endif
  esp_err_t ret = lock_driver();
  if (ret != ESP_OK) {
    return ret;
  }

  if (!enable) {
    ret = update_reg_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, 0);
    (void)gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
    unlock_driver();
    return ret;
  }

  uint8_t vbus_adc = 0;
  ret = read_reg_unlocked(REG11_VBUS_ADC, &vbus_adc);
  if (ret != ESP_OK || (vbus_adc & REG11_VBUS_GOOD) != 0) {
    unlock_driver();
    return ret != ESP_OK ? ret : ESP_ERR_INVALID_STATE;
  }

  /* Flipper's capacitive-load startup: 2.15 A briefly, then the requested
   * limit. */
  ret = update_reg_unlocked(REG0A_BOOST_CONTROL, REG0A_BOOST_LIM_MASK, OTG_START_CURRENT_CODE);
  if (ret == ESP_OK) {
    ret = gpio_set_level(GPIO_CHARGER_OTG_PIN, 1);
  }
  if (ret == ESP_OK) {
    ret = update_reg_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, REG03_OTG_CONFIG);
  }
  if (ret == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(35));
    uint8_t status = 0;
    uint8_t fault_latched = 0;
    uint8_t fault = 0;
    ret = read_reg_unlocked(REG0B_STATUS, &status);
    if (ret == ESP_OK) {
      ret = read_reg_unlocked(REG0C_FAULT, &fault_latched);
    }
    if (ret == ESP_OK) {
      ret = read_reg_unlocked(REG0C_FAULT, &fault);
    }
    bool active = ((status & REG0B_VBUS_STAT_MASK) >> 5) == VBUS_STATUS_OTG;
    if (ret != ESP_OK || !active || (fault & FAULT_BOOST) != 0) {
      (void)update_reg_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, 0);
      (void)gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
      if (ret == ESP_OK) {
        ret = ESP_FAIL;
      }
    }
  }

  (void)update_reg_unlocked(REG0A_BOOST_CONTROL, REG0A_BOOST_LIM_MASK, s_otg_current_code);
  unlock_driver();
  return ret;
}

#define USB_HOST_MIN_BATTERY_MV     3500
#define USB_HOST_MAX_CURRENT_MA     1500
#define USB_HOST_DEFAULT_CURRENT_MA 500
#define USB_HOST_BOOST_VOLTAGE_CODE 7
#define USB_HOST_BOOST_START_MS     35

static esp_err_t host_current_code(uint16_t current_ma, uint8_t *out_code) {
  if (current_ma < USB_HOST_DEFAULT_CURRENT_MA || current_ma > USB_HOST_MAX_CURRENT_MA)
    return ESP_ERR_INVALID_ARG;
  *out_code = 0;
  for (uint8_t code = 1; code <= REG0A_BOOST_LIM_MASK; ++code) {
    if (s_boost_current_ma[code] > current_ma)
      break;
    *out_code = code;
  }
  return ESP_OK;
}

esp_err_t bq25896_host_set_current_limit(uint16_t current_ma) {
  uint8_t code = 0;
  esp_err_t ret = host_current_code(current_ma, &code);
  if (ret != ESP_OK)
    return ret;
  if (!husb320_host_mode())
    return ESP_ERR_INVALID_STATE;
  ret = lock_driver();
  if (ret != ESP_OK)
    return ret;
  uint8_t control = 0;
  ret = read_reg_unlocked(REG03_POWER_CONTROL, &control);
  if (ret == ESP_OK && !(control & REG03_OTG_CONFIG))
    ret = ESP_ERR_INVALID_STATE;
  if (ret == ESP_OK)
    ret = pack_write_unlocked(REG0A_BOOST_CONTROL, REG0A_BOOST_LIM_MASK, code);
  unlock_driver();
  return ret;
}

static esp_err_t host_power(bool enabled, uint16_t current_ma, uint16_t minimum_mv);

esp_err_t bq25896_host_power(bool enabled) {
  return bq25896_host_power_with_limit(enabled, USB_HOST_DEFAULT_CURRENT_MA);
}

esp_err_t bq25896_host_power_with_limit(bool enabled, uint16_t current_ma) {
  return host_power(enabled, current_ma, USB_HOST_MIN_BATTERY_MV);
}
esp_err_t bq25896_host_power_low_load(bool enabled) {
  return host_power(enabled, USB_HOST_DEFAULT_CURRENT_MA, BQ25896_LOW_POWER_START_MV);
}
esp_err_t bq25896_host_diagnostic_get(bq25896_host_diagnostic_t *out_diagnostic) {
  if (out_diagnostic == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_host_diagnostic_lock);
  *out_diagnostic = s_host_diagnostic;
  portEXIT_CRITICAL(&s_host_diagnostic_lock);
  return ESP_OK;
}

const char *bq25896_host_stage_name(bq25896_host_stage_t stage) {
  static const char *const names[BQ25896_HOST_STAGE_COUNT] = {"none",
                                                              "current-limit",
                                                              "attachment",
                                                              "telemetry",
                                                              "adc-invalid",
                                                              "low-battery",
                                                              "fault",
                                                              "recovery",
                                                              "external-vbus",
                                                              "driver-lock",
                                                              "vbus-recheck",
                                                              "charge-disable",
                                                              "boost-limit",
                                                              "otg-pin",
                                                              "otg-enable",
                                                              "startup-status",
                                                              "startup-fault",
                                                              "boost-check",
                                                              "ready"};
  return (unsigned)stage < BQ25896_HOST_STAGE_COUNT ? names[stage] : "unknown";
}

static void publish_host_diagnostic(bq25896_host_diagnostic_t *diagnostic, bool is_start) {
  portENTER_CRITICAL(&s_host_diagnostic_lock);
  if (is_start) {
    diagnostic->sequence = ++s_host_diagnostic_sequence;
    if (diagnostic->sequence == 0)
      diagnostic->sequence = ++s_host_diagnostic_sequence;
  }
  if (is_start || diagnostic->sequence == s_host_diagnostic.sequence)
    s_host_diagnostic = *diagnostic;
  portEXIT_CRITICAL(&s_host_diagnostic_lock);
}

static esp_err_t host_power(bool enabled, uint16_t current_ma, uint16_t minimum_mv) {
  bool attached = false;
  esp_err_t ret = ESP_OK;
  uint8_t current_code = 0;
  bq25896_host_diagnostic_t diagnostic = {
      .current_limit_ma = current_ma, .minimum_mv = minimum_mv, .otg_command = -1};
  if (enabled) {
    diagnostic.attempted_at_us = esp_timer_get_time();
    diagnostic.stage = BQ25896_HOST_STAGE_CURRENT_LIMIT;
    diagnostic.error = ESP_ERR_NOT_FINISHED;
    publish_host_diagnostic(&diagnostic, true);
    ret = host_current_code(current_ma, &current_code);
    if (ret != ESP_OK)
      goto finish;
    diagnostic.stage = BQ25896_HOST_STAGE_ATTACHMENT;
    ret = husb320_host_attached(&attached);
    diagnostic.attached = attached;
    if (ret != ESP_OK || !attached) {
      ESP_LOGW(TAG,
               "Host power attachment rejected: attached=%d error=%s",
               attached,
               esp_err_to_name(ret));
      if (ret == ESP_OK)
        ret = ESP_ERR_INVALID_STATE;
      goto finish;
    }
    diagnostic.stage = BQ25896_HOST_STAGE_TELEMETRY;
    bq25896_telem_t telemetry = {0};
    ret = bq25896_read_telemetry(&telemetry);
    diagnostic.has_telemetry = ret == ESP_OK;
    diagnostic.adc_valid = telemetry.adc_valid;
    diagnostic.voltage_valid = telemetry.adc_valid;
    diagnostic.battery_mv = telemetry.vbat_mv;
    diagnostic.is_recovery_required = telemetry.is_recovery_required;
    diagnostic.vbus_good = telemetry.vbus_good;
    diagnostic.status = telemetry.raw_status;
    diagnostic.fault_latched = telemetry.fault_latched;
    diagnostic.fault_live = telemetry.fault_live;
    if (ret != ESP_OK)
      goto finish;
    bool voltage_valid = telemetry.adc_valid;
    uint16_t battery_mv = telemetry.vbat_mv;
    if (minimum_mv == BQ25896_LOW_POWER_START_MV) {
      // Below SYS_MIN the charger ADC may not run on battery; use a fresh electrical gauge read.
      bq27220_sample_t gauge;
      if (bq27220_read_electrical(&gauge) == ESP_OK) {
        voltage_valid = true;
        battery_mv = gauge.voltage_mv;
        diagnostic.voltage_from_gauge = true;
      }
    }
    diagnostic.voltage_valid = voltage_valid;
    diagnostic.battery_mv = battery_mv;
    if (!voltage_valid || battery_mv < minimum_mv || telemetry.fault_live ||
        telemetry.is_recovery_required || telemetry.vbus_good) {
      diagnostic.stage = !voltage_valid                   ? BQ25896_HOST_STAGE_ADC_INVALID
                         : battery_mv < minimum_mv        ? BQ25896_HOST_STAGE_LOW_BATTERY
                         : telemetry.fault_live           ? BQ25896_HOST_STAGE_FAULT
                         : telemetry.is_recovery_required ? BQ25896_HOST_STAGE_RECOVERY
                                                          : BQ25896_HOST_STAGE_EXTERNAL_VBUS;
      ESP_LOGW(TAG,
               "Host power guard: voltage_valid=%d battery=%u mV fault=0x%02X recovery=%d vbus=%d",
               voltage_valid,
               (unsigned)battery_mv,
               telemetry.fault_live,
               telemetry.is_recovery_required,
               telemetry.vbus_good);
      ret = ESP_ERR_INVALID_STATE;
      goto finish;
    }
  }
  diagnostic.stage = BQ25896_HOST_STAGE_DRIVER_LOCK;
  ret = lock_driver();
  if (ret != ESP_OK)
    goto finish;
  if (!enabled) {
    ret = pack_write_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, 0);
    esp_err_t pin = gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
    if (ret == ESP_OK)
      ret = pin;
  } else {
    uint8_t vbus = 0;
    diagnostic.stage = BQ25896_HOST_STAGE_VBUS_RECHECK;
    ret = read_reg_unlocked(REG11_VBUS_ADC, &vbus);
    diagnostic.reg11 = vbus;
    diagnostic.has_reg11 = ret == ESP_OK;
    if (ret == ESP_OK && (vbus & REG11_VBUS_GOOD)) {
      ESP_LOGW(TAG, "Host power refused: external VBUS detected, REG11=0x%02X", vbus);
      ret = ESP_ERR_INVALID_STATE;
    }
    // Source current is bounded by the board ceiling before enabling boost.
    if (ret == ESP_OK) {
      diagnostic.stage = BQ25896_HOST_STAGE_CHARGE_DISABLE;
      ret = pack_write_unlocked(REG03_POWER_CONTROL, REG03_CHG_CONFIG, 0);
    }
    if (ret == ESP_OK) {
      diagnostic.stage = BQ25896_HOST_STAGE_BOOST_LIMIT;
      ret = pack_write_unlocked(REG0A_BOOST_CONTROL,
                                REG0A_BOOSTV_MASK | REG0A_BOOST_LIM_MASK,
                                (USB_HOST_BOOST_VOLTAGE_CODE << 4) | current_code);
    }
    if (ret == ESP_OK) {
      diagnostic.stage = BQ25896_HOST_STAGE_OTG_PIN;
      ret = gpio_set_level(GPIO_CHARGER_OTG_PIN, 1);
      if (ret == ESP_OK)
        diagnostic.otg_command = 1;
    }
    if (ret == ESP_OK) {
      diagnostic.stage = BQ25896_HOST_STAGE_OTG_ENABLE;
      ret = pack_write_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, REG03_OTG_CONFIG);
    }
    if (ret == ESP_OK) {
      vTaskDelay(pdMS_TO_TICKS(USB_HOST_BOOST_START_MS));
      uint8_t status = 0, fault = 0;
      diagnostic.stage = BQ25896_HOST_STAGE_STARTUP_STATUS;
      ret = read_reg_unlocked(REG0B_STATUS, &status);
      diagnostic.status = status;
      diagnostic.has_startup_status = ret == ESP_OK;
      if (ret == ESP_OK) {
        diagnostic.stage = BQ25896_HOST_STAGE_STARTUP_FAULT;
        // TI BQ25896 9.2.9.3: the first fault read is history; only the second is live.
        ret = read_reg_unlocked(REG0C_FAULT, &diagnostic.startup_fault_latched);
        diagnostic.has_startup_fault_latched = ret == ESP_OK;
        if (ret == ESP_OK) {
          ret = read_reg_unlocked(REG0C_FAULT, &fault);
          diagnostic.startup_fault = fault;
          diagnostic.has_startup_fault = ret == ESP_OK;
        }
      }
      if (ret == ESP_OK) {
        diagnostic.stage = BQ25896_HOST_STAGE_STARTUP_VERIFY;
        if (((status & REG0B_VBUS_STAT_MASK) >> 5) != VBUS_STATUS_OTG || (fault & FAULT_BOOST)) {
          // Capture whether hardware cleared OTG_CONFIG (e.g. OVP) before rollback.
          diagnostic.has_startup_reg03 =
              read_reg_unlocked(REG03_POWER_CONTROL, &diagnostic.startup_reg03) == ESP_OK;
          ESP_LOGW(TAG,
                   "Host boost startup failed: status=0x%02X latched=0x%02X live=0x%02X OTG_cmd=%d",
                   status,
                   diagnostic.startup_fault_latched,
                   fault,
                   diagnostic.otg_command);
          ret = ESP_ERR_INVALID_STATE;
        }
      }
    }
    if (ret != ESP_OK) {
      (void)pack_write_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, 0);
      (void)gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
    }
  }
  unlock_driver();
finish:
  if (enabled) {
    diagnostic.error = ret;
    if (ret == ESP_OK)
      diagnostic.stage = BQ25896_HOST_STAGE_READY;
    publish_host_diagnostic(&diagnostic, false);
  }
  return ret;
}

bool bq25896_get_otg_enable(void) {
  uint8_t value = 0;
  return bq25896_read_register(REG03_POWER_CONTROL, &value) == ESP_OK &&
         (value & REG03_OTG_CONFIG) != 0 && gpio_get_level(GPIO_CHARGER_OTG_PIN) != 0;
}

esp_err_t bq25896_power_off(void) {
  esp_err_t ret = ensure_lock();
  if (ret != ESP_OK)
    return ret;
  // A one-shot telemetry transaction can outlast the ordinary driver lock timeout.
  if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(POWER_OFF_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;

  ret = pack_write_unlocked(REG03_POWER_CONTROL, REG03_OTG_CONFIG, 0);
  if (ret == ESP_OK)
    ret = gpio_set_level(GPIO_CHARGER_OTG_PIN, 0);
  uint8_t control = 0;
  if (ret == ESP_OK)
    ret = read_reg_unlocked(REG09_MISC_CONTROL, &control);
  if (ret == ESP_OK) {
    // TI 9.2.10 / REG09: the delayed cut is the final command, after checked preparation.
    const uint8_t mask = REG09_BATFET_DIS | REG09_BATFET_DLY | REG09_BATFET_RST_EN;
    uint8_t packet[] = {REG09_MISC_CONTROL,
                        (control & (uint8_t)~mask) | REG09_BATFET_DIS | REG09_BATFET_DLY};
    ret = i2c_master_transmit(s_dev, packet, sizeof(packet), I2C_TIMEOUT_MS);
    note_i2c_result(ret);
  }
  unlock_driver();
  if (ret == ESP_OK) {
    ESP_LOGW(TAG, "ship mode requested; power falls when external VBUS is removed");
  }
  return ret;
}

uint8_t bq25896_reg_raw(uint8_t reg) {
  uint8_t value = 0;
  (void)bq25896_read_register(reg, &value);
  return value;
}
