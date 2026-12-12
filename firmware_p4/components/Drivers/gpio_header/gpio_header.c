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

#include "gpio_header.h"

#include <stddef.h>
#include "pin_def.h"
#include "header_pin_lease.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"

#define HDR_PWM_MODE  LEDC_LOW_SPEED_MODE
#define HDR_PWM_TIMER LEDC_TIMER_1
#define HDR_PWM_CH    LEDC_CHANNEL_1
#define HDR_PWM_RES   LEDC_TIMER_10_BIT
#define HDR_PWM_FREQ  1000
#define HDR_PWM_MAX   1023
#define HDR_DUTY_FULL 100

static const char *TAG = "GPIO_HEADER";

static const gpio_hdr_info_t HEADER[GPIO_HEADER_COUNT] = {
    {1, -1, GPIO_HDR_GND, "GND", "Ground", ""},
    {2, GPIO_USB_MUX_SEL_PIN, GPIO_HDR_LOCKED, "GPIO19", "USB mux", "USB data routing"},
    {3, GPIO_I2C_SDA_PIN, GPIO_HDR_I2C_BUS, "GPIO31", "I2C SDA", "charger/gauge/LED/haptic"},
    {4, GPIO_I2C_SCL_PIN, GPIO_HDR_I2C_BUS, "GPIO30", "I2C SCL", "charger/gauge/LED/haptic"},
    {5, GPIO_P4_UART0_TX_PIN, GPIO_HDR_CONSOLE, "GPIO38", "UART0 TX", "console / CP2105"},
    {6, GPIO_P4_UART0_RX_PIN, GPIO_HDR_CONSOLE, "GPIO37", "UART0 RX", "console / CP2105"},
    {7,
     GPIO_USB_DEBUG_DM_PIN,
     GPIO_HDR_LOCKED,
     "GPIO24",
     "Debug USB D-",
     "header SPI control / debug PHY"},
    {8, -1, GPIO_HDR_GND, "GND", "Ground", ""},
    {9,
     GPIO_USB_DEBUG_DP_PIN,
     GPIO_HDR_LOCKED,
     "GPIO25",
     "Debug USB D+",
     "header SPI CS / debug PHY"},
    {10, -1, GPIO_HDR_POWER, "3.3V", "3V3 rail", "regulated, shared"},
    {11, -1, GPIO_HDR_GND, "GND", "Ground", ""},
    {12,
     GPIO_RFID_LF_MOD_PIN,
     GPIO_HDR_PERIPH,
     "GPIO11",
     "RFID LF",
     "LF modulation through 1 kOhm"},
    {13,
     GPIO_GPS_UART_RX_PIN,
     GPIO_HDR_FREE,
     "GPIO12",
     "External GPIO",
     "GPS RX diagnostic / 1 kOhm"},
    {14, GPIO_SPI_SCLK_PIN, GPIO_HDR_SPI_BUS, "GPIO21", "SPI SCLK", "display + radios"},
    {15, GPIO_CHARGER_OTG_PIN, GPIO_HDR_LOCKED, "GPIO33", "Charger OTG", "USB host power output"},
    {16, GPIO_SPI_MISO_PIN, GPIO_HDR_SPI_BUS, "GPIO23", "SPI MISO", "display + radios"},
    {17, GPIO_SPI_MOSI_PIN, GPIO_HDR_SPI_BUS, "GPIO22", "SPI MOSI", "display + radios"},
    {18, -1, GPIO_HDR_POWER, "VSYS", "System rail", "not a fixed 5 V supply"},
};

static gpio_hdr_mode_t s_mode[GPIO_HEADER_COUNT];
static bool s_out_level[GPIO_HEADER_COUNT];
static uint8_t s_duty[GPIO_HEADER_COUNT];
static bool s_is_changed[GPIO_HEADER_COUNT];
static bool s_is_pwm_ready;
static uint32_t s_pin_lease;
static bool s_has_io_error;
static bool s_is_pwm_channel_ready;

static bool idx_ok(int idx) {
  return idx >= 0 && idx < GPIO_HEADER_COUNT;
}

static esp_err_t configure_pad(int gpio, gpio_mode_t mode) {
  gpio_config_t config = {.pin_bit_mask = 1ULL << gpio,
                          .mode = mode,
                          .pull_up_en = GPIO_PULLUP_DISABLE,
                          .pull_down_en = GPIO_PULLDOWN_DISABLE,
                          .intr_type = GPIO_INTR_DISABLE};
  return gpio_config(&config);
}

static esp_err_t check_io(esp_err_t error) {
  if (error != ESP_OK) {
    if (!s_has_io_error)
      ESP_LOGE(TAG, "Header I/O failed: %s; close before retry", esp_err_to_name(error));
    s_has_io_error = true;
  }
  return error;
}

static esp_err_t pwm_start(int gpio, uint8_t duty_pct) {
  ledc_timer_config_t timer = {.speed_mode = HDR_PWM_MODE,
                               .timer_num = HDR_PWM_TIMER,
                               .duty_resolution = HDR_PWM_RES,
                               .freq_hz = HDR_PWM_FREQ,
                               .clk_cfg = LEDC_AUTO_CLK};
  esp_err_t error = ledc_timer_config(&timer);
  if (error != ESP_OK)
    return error;
  s_is_pwm_ready = true;
  error = ledc_timer_resume(HDR_PWM_MODE, HDR_PWM_TIMER);
  if (error != ESP_OK)
    return error;
  ledc_channel_config_t channel = {.gpio_num = gpio,
                                   .speed_mode = HDR_PWM_MODE,
                                   .channel = HDR_PWM_CH,
                                   .timer_sel = HDR_PWM_TIMER,
                                   .duty = (uint32_t)duty_pct * HDR_PWM_MAX / HDR_DUTY_FULL,
                                   .hpoint = 0};
  error = ledc_channel_config(&channel);
  if (error == ESP_OK)
    s_is_pwm_channel_ready = true;
  return error;
}

static esp_err_t pwm_stop(void) {
  if (s_is_pwm_channel_ready) {
    esp_err_t error = ledc_stop(HDR_PWM_MODE, HDR_PWM_CH, 0);
    if (error != ESP_OK)
      return error;
    s_is_pwm_channel_ready = false;
  }
  if (s_is_pwm_ready) {
    esp_err_t error = ledc_timer_pause(HDR_PWM_MODE, HDR_PWM_TIMER);
    if (error != ESP_OK)
      return error;
    s_is_pwm_ready = false;
  }
  return ESP_OK;
}

esp_err_t gpio_header_begin(void) {
  if (s_pin_lease != 0)
    return ESP_ERR_INVALID_STATE;
  uint32_t token = 0;
  esp_err_t error = header_pin_lease_acquire(&token);
  if (error != ESP_OK)
    return error;
  s_pin_lease = token;
  s_has_io_error = false;
  for (int i = 0; i < GPIO_HEADER_COUNT; i++) {
    s_mode[i] = GPIO_HDR_MODE_INPUT;
    s_out_level[i] = false;
    s_duty[i] = 0;
    s_is_changed[i] = false;
  }
  return ESP_OK;
}

int gpio_header_count(void) {
  return GPIO_HEADER_COUNT;
}

const gpio_hdr_info_t *gpio_header_info(int idx) {
  return idx_ok(idx) ? &HEADER[idx] : NULL;
}

bool gpio_header_is_actionable(int idx) {
  if (!idx_ok(idx) || HEADER[idx].gpio < 0)
    return false;
  return HEADER[idx].klass == GPIO_HDR_FREE;
}

gpio_hdr_mode_t gpio_header_mode(int idx) {
  return idx_ok(idx) ? s_mode[idx] : GPIO_HDR_MODE_INPUT;
}

esp_err_t gpio_header_set_mode(int idx, gpio_hdr_mode_t mode) {
  if (!gpio_header_is_actionable(idx))
    return ESP_ERR_NOT_ALLOWED;
  if (mode < GPIO_HDR_MODE_INPUT || mode > GPIO_HDR_MODE_PWM)
    return ESP_ERR_INVALID_ARG;
  if (s_pin_lease == 0 || s_has_io_error)
    return ESP_ERR_INVALID_STATE;
  int gpio = HEADER[idx].gpio;
  s_is_changed[idx] = true;
  esp_err_t error = pwm_stop();
  if (error != ESP_OK)
    return check_io(error);
  switch (mode) {
    case GPIO_HDR_MODE_OUTPUT:
      error = gpio_set_level(gpio, s_out_level[idx]);
      if (error == ESP_OK)
        error = configure_pad(gpio, GPIO_MODE_OUTPUT);
      break;
    case GPIO_HDR_MODE_PWM:
      error = pwm_start(gpio, s_duty[idx]);
      break;
    case GPIO_HDR_MODE_INPUT:
      error = configure_pad(gpio, GPIO_MODE_INPUT);
      break;
    case GPIO_HDR_MODE_HIZ:
      error = configure_pad(gpio, GPIO_MODE_DISABLE);
      break;
    default:
      return ESP_ERR_INVALID_ARG;
  }
  if (error == ESP_OK)
    s_mode[idx] = mode;
  return check_io(error);
}

esp_err_t gpio_header_write(int idx, bool level) {
  if (!gpio_header_is_actionable(idx))
    return ESP_ERR_NOT_ALLOWED;
  if (s_pin_lease == 0 || s_has_io_error || s_mode[idx] != GPIO_HDR_MODE_OUTPUT)
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = gpio_set_level(HEADER[idx].gpio, level);
  if (error == ESP_OK)
    s_out_level[idx] = level;
  return check_io(error);
}

bool gpio_header_level(int idx) {
  return idx_ok(idx) ? s_out_level[idx] : false;
}

int gpio_header_read(int idx) {
  if (!gpio_header_is_actionable(idx) || s_pin_lease == 0 || s_has_io_error)
    return -1;
  if (!s_is_changed[idx] || s_mode[idx] != GPIO_HDR_MODE_INPUT)
    return -1;
  return gpio_get_level(HEADER[idx].gpio);
}

esp_err_t gpio_header_pwm_duty(int idx, uint8_t duty_pct) {
  if (s_pin_lease == 0 || s_has_io_error || !gpio_header_is_actionable(idx) ||
      s_mode[idx] != GPIO_HDR_MODE_PWM)
    return ESP_ERR_INVALID_STATE;
  if (duty_pct > HDR_DUTY_FULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error =
      ledc_set_duty(HDR_PWM_MODE, HDR_PWM_CH, (uint32_t)duty_pct * HDR_PWM_MAX / HDR_DUTY_FULL);
  if (error == ESP_OK)
    error = ledc_update_duty(HDR_PWM_MODE, HDR_PWM_CH);
  if (error == ESP_OK)
    s_duty[idx] = duty_pct;
  return check_io(error);
}

uint8_t gpio_header_pwm_get(int idx) {
  return idx_ok(idx) ? s_duty[idx] : 0;
}

esp_err_t gpio_header_restore_all(void) {
  if (s_pin_lease == 0)
    return ESP_OK;
  esp_err_t error = pwm_stop();
  if (error != ESP_OK)
    return check_io(error);
  for (int i = 0; i < GPIO_HEADER_COUNT; i++) {
    if (!s_is_changed[i])
      continue;
    error = configure_pad(HEADER[i].gpio, GPIO_MODE_DISABLE);
    if (error != ESP_OK)
      return check_io(error);
    s_mode[i] = GPIO_HDR_MODE_HIZ;
    s_out_level[i] = false;
    s_duty[i] = 0;
    s_is_changed[i] = false;
  }
  error = header_pin_lease_release(s_pin_lease);
  if (error == ESP_OK) {
    s_pin_lease = 0;
    s_has_io_error = false;
  }
  return check_io(error);
}
