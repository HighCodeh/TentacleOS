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

#include "board_pins.h"

#include <stddef.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_sleep.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"

#include "pin_def.h"

static const char *TAG = "BOARD_PINS";

#define BOARD_C5_SLEEP_MAGIC 0x43534C50U
static RTC_NOINIT_ATTR uint32_t s_c5_sleep_intent;
static RTC_NOINIT_ATTR uint32_t s_c5_sleep_inverse;

#define BOARD_SAFE_OUTPUT_LEVEL 0
#define BOARD_C5_RESET_ASSERTED 1
#define BOARD_C5_BOOT_ASSERTED  1
#define BOARD_C5_BOOT_SETTLE_MS 10
#define BOARD_C5_RESET_HOLD_MS  20

static const gpio_num_t SAFE_OUTPUTS[] = {
    GPIO_C5_RESET_PIN, GPIO_C5_BOOT_PIN, GPIO_USB_MUX_SEL_PIN, GPIO_CHARGER_OTG_PIN};

esp_err_t board_pins_init(void) {
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1) {
    esp_err_t error = rtc_gpio_hold_dis(GPIO_BTN_BACK_PIN);
    if (error == ESP_OK)
      error = rtc_gpio_deinit(GPIO_BTN_BACK_PIN);
    if (error != ESP_OK)
      return error;
  }
  for (size_t i = 0; i < sizeof(SAFE_OUTPUTS) / sizeof(SAFE_OUTPUTS[0]); i++) {
    // Preload the latch before enabling output to avoid an assertion pulse.
    esp_err_t ret = gpio_set_level(SAFE_OUTPUTS[i], BOARD_SAFE_OUTPUT_LEVEL);
    if (ret == ESP_OK) {
      const gpio_config_t config = {
          .pin_bit_mask = 1ULL << SAFE_OUTPUTS[i],
          .mode = GPIO_MODE_OUTPUT,
          .pull_up_en = GPIO_PULLUP_DISABLE,
          .pull_down_en = GPIO_PULLDOWN_DISABLE,
          .intr_type = GPIO_INTR_DISABLE,
      };
      ret = gpio_config(&config);
    }
    if (ret == ESP_OK)
      ret = gpio_hold_dis(SAFE_OUTPUTS[i]);
    if (ret != ESP_OK) {
      ESP_LOGE(TAG, "Safe GPIO %d failed: %s", SAFE_OUTPUTS[i], esp_err_to_name(ret));
      return ret;
    }
  }
  if (esp_reset_reason() != ESP_RST_POWERON && s_c5_sleep_intent == BOARD_C5_SLEEP_MAGIC &&
      s_c5_sleep_inverse == ~BOARD_C5_SLEEP_MAGIC) {
    esp_err_t error = board_pins_wake_c5();
    if (error != ESP_OK)
      return error;
  } else {
    board_pins_note_c5_sleep(false);
  }
  ESP_LOGI(TAG, "High Boy V2.03 safe outputs initialized");
  return ESP_OK;
}

esp_err_t board_pins_prepare_download_p4(void) {
  if (esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE) ||
      esp_efuse_read_field_bit(ESP_EFUSE_DIS_FORCE_DOWNLOAD)) {
    return ESP_ERR_NOT_SUPPORTED;
  }

  REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
  return REG_GET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT) != 0 ? ESP_OK
                                                                                         : ESP_FAIL;
}

esp_err_t board_pins_reset_c5(void) {
  // T13/T14 invert the P4 controls; zero releases both C5 EN and BOOT.
  esp_err_t ret = gpio_set_level(GPIO_C5_BOOT_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  if (ret != ESP_OK)
    return ret;
  vTaskDelay(pdMS_TO_TICKS(BOARD_C5_BOOT_SETTLE_MS));
  ret = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_C5_RESET_ASSERTED);
  if (ret == ESP_OK)
    vTaskDelay(pdMS_TO_TICKS(BOARD_C5_RESET_HOLD_MS));
  esp_err_t release = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  if (release != ESP_OK)
    return release;
  return ret;
}

esp_err_t board_pins_download_c5(void) {
  // Keep T14 asserted through external programmer resets until P4 restarts.
  esp_err_t ret = gpio_set_level(GPIO_C5_BOOT_PIN, BOARD_C5_BOOT_ASSERTED);
  if (ret == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(BOARD_C5_BOOT_SETTLE_MS));
    ret = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_C5_RESET_ASSERTED);
    if (ret == ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(BOARD_C5_RESET_HOLD_MS));
  }
  esp_err_t release = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  if (release != ESP_OK)
    ret = release;
  if (ret != ESP_OK) {
    esp_err_t boot_release = gpio_set_level(GPIO_C5_BOOT_PIN, BOARD_SAFE_OUTPUT_LEVEL);
    if (boot_release != ESP_OK)
      ret = boot_release;
    ESP_LOGE(TAG, "C5 download GPIO sequence failed: %s", esp_err_to_name(ret));
  }
  return ret;
}

esp_err_t board_pins_prepare_sleep(void) {
  if (!rtc_gpio_is_valid_gpio(GPIO_BTN_BACK_PIN) || gpio_get_level(GPIO_BTN_BACK_PIN) == 0)
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = rtc_gpio_pullup_en(GPIO_BTN_BACK_PIN);
  if (error == ESP_OK)
    error = rtc_gpio_pulldown_dis(GPIO_BTN_BACK_PIN);
  // Automatic light sleep leaves a timer wake armed; deep sleep must not inherit it.
  if (error == ESP_OK)
    error = esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  if (error == ESP_OK)
    error = esp_sleep_enable_ext1_wakeup_io(1ULL << GPIO_BTN_BACK_PIN, ESP_EXT1_WAKEUP_ANY_LOW);
  return error;
}

void board_pins_note_c5_sleep(bool may_sleep) {
  s_c5_sleep_intent = may_sleep ? BOARD_C5_SLEEP_MAGIC : 0;
  s_c5_sleep_inverse = may_sleep ? ~BOARD_C5_SLEEP_MAGIC : 0;
}

esp_err_t board_pins_wake_c5(void) {
  esp_err_t error = board_pins_reset_c5();
  if (error == ESP_OK)
    board_pins_note_c5_sleep(false);
  return error;
}

esp_err_t board_pins_hold_c5_controls(void) {
  esp_err_t error = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  if (error == ESP_OK)
    error = gpio_set_level(GPIO_C5_BOOT_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  if (error == ESP_OK)
    error = gpio_hold_en(GPIO_C5_RESET_PIN);
  if (error == ESP_OK)
    error = gpio_hold_en(GPIO_C5_BOOT_PIN);
  if (error != ESP_OK) {
    (void)gpio_hold_dis(GPIO_C5_RESET_PIN);
    (void)gpio_hold_dis(GPIO_C5_BOOT_PIN);
  }
  return error;
}

esp_err_t board_pins_cancel_sleep(void) {
  esp_err_t error = gpio_hold_dis(GPIO_C5_RESET_PIN);
  if (error == ESP_OK)
    error = gpio_set_level(GPIO_C5_RESET_PIN, BOARD_SAFE_OUTPUT_LEVEL);
  esp_err_t boot_error = gpio_hold_dis(GPIO_C5_BOOT_PIN);
  if (error == ESP_OK)
    error = boot_error;
  esp_err_t wake_error = esp_sleep_disable_ext1_wakeup_io(1ULL << GPIO_BTN_BACK_PIN);
  esp_err_t hold_error = rtc_gpio_hold_dis(GPIO_BTN_BACK_PIN);
  esp_err_t mux_error = rtc_gpio_deinit(GPIO_BTN_BACK_PIN);
  if (error != ESP_OK)
    return error;
  if (wake_error != ESP_OK)
    return wake_error;
  return hold_error != ESP_OK ? hold_error : mux_error;
}

esp_err_t board_pins_prepare_light_sleep(void) {
  // Do not float chip selects, reset, backlight or power-control outputs.
  for (gpio_num_t pin = 0; pin < GPIO_NUM_MAX; pin++) {
    if (!GPIO_IS_VALID_GPIO(pin))
      continue;
    gpio_io_config_t config;
    esp_err_t error = gpio_get_io_config(pin, &config);
    if (error == ESP_OK && (config.oe || config.oe_ctrl_by_periph))
      error = gpio_sleep_sel_dis(pin);
    if (error != ESP_OK)
      return error;
  }
  return ESP_OK;
}
