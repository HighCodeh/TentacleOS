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

#include "host_link_config.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"

#include "audio_i2s.h"
#include "battery_service.h"
#include "led_control.h"
#include "haptic.h"
#include "lvgl_glue.h"
#include "spi_protocol.h"
#include "st7789.h"
#include "sys_time.h"
#include "tos_config.h"
#include "tos_storage_paths.h"
#include "ui_manager.h"

static const char *TAG = "HOST_CONFIG";

#define CFG_CLOCK_MIN UINT64_C(1735689600)
#define CFG_CLOCK_MAX UINT64_C(4102444799)

#define CFG_RGB_MAX        0xFFFFFF
#define CFG_STATUS_SIZE    5
#define CFG_BODY_MAX       16
#define ROTATION_LANDSCAPE 2
#define ROTATION_PORTRAIT  1
#define CFG_PERCENT_MAX    100
#define CFG_HAPTIC_MIN     20

typedef struct {
  uint8_t section;
  uint8_t body[CFG_BODY_MAX];
} cfg_job_t;

static atomic_bool s_is_pending;
static atomic_int_least32_t s_last_error;
static uint32_t s_ticket;

static void config_apply_cb(void *arg) {
  esp_err_t error = ESP_OK;
  cfg_job_t *job = (cfg_job_t *)arg;
  switch (job->section) {
    case SPI_CFG_SECTION_CLOCK: {
      uint64_t epoch;
      memcpy(&epoch, job->body, sizeof(epoch));
      error = sys_time_set((time_t)epoch, SYS_TIME_SOURCE_HOST);
      break;
    }
    case SPI_CFG_SECTION_DISPLAY: {
      spi_cfg_display_t d;
      memcpy(&d, job->body, sizeof(d));
      g_config_screen.brightness = d.brightness;
      g_config_screen.rotation = d.rotation;
      g_config_screen.auto_lock_seconds = d.auto_lock_seconds;
      g_config_screen.auto_dim = d.auto_dim != 0;
      error = tos_config_save(TOS_PATH_CONFIG_SCREEN, "screen");
      lcd_apply_brightness((uint8_t)g_config_screen.brightness);
      if ((g_config_screen.rotation == ROTATION_LANDSCAPE) != lvgl_glue_is_landscape())
        lvgl_glue_toggle_rotation();
      break;
    }
    case SPI_CFG_SECTION_HAPTIC_INTENSITY:
      g_config_system.vibration_intensity = job->body[0];
      haptic_set_feedback_intensity(job->body[0]);
      error = tos_config_save(TOS_PATH_CONFIG_SYSTEM, "system");
      break;
    case SPI_CFG_SECTION_UI_SOUND:
      g_config_system.ui_sound_fx = job->body[0] != 0;
      error = tos_config_save(TOS_PATH_CONFIG_SYSTEM, "system");
      break;
    case SPI_CFG_SECTION_SOUND: {
      spi_cfg_sound_t s;
      memcpy(&s, job->body, sizeof(s));
      g_config_system.volume = s.volume;
      g_config_system.vibration = s.vibration != 0;
      error = tos_config_save(TOS_PATH_CONFIG_SYSTEM, "system");
      audio_i2s_set_volume(s.volume);
      break;
    }
    case SPI_CFG_SECTION_CONNECTIVITY: {
      spi_cfg_connectivity_t c;
      memcpy(&c, job->body, sizeof(c));
      g_config_wifi.enabled = c.wifi_enabled != 0;
      g_config_ble.enabled = c.ble_enabled != 0;
      error = tos_config_save(TOS_PATH_CONFIG_WIFI, "wifi");
      esp_err_t ble_error = tos_config_save(TOS_PATH_CONFIG_BLE, "ble");
      if (error == ESP_OK)
        error = ble_error;
      break;
    }
    case SPI_CFG_SECTION_CHARGE_LIMIT: {
      uint16_t limit;
      memcpy(&limit, job->body, sizeof(limit));
      error = battery_service_set_charge_limit(limit);
      break;
    }
    case SPI_CFG_SECTION_POWER:
      error = tos_config_set_power_saving(job->body[0] != 0);
      break;
    case SPI_CFG_SECTION_LED_COLORS: {
      spi_cfg_led_colors_t colors;
      memcpy(&colors, job->body, sizeof(colors));
      g_config_led.info_color = colors.info;
      g_config_led.warning_color = colors.warning;
      g_config_led.error_color = colors.error;
      error = tos_config_save(TOS_PATH_CONFIG_LED, "led");
      led_set_signal_config(colors.info, colors.warning, colors.error, g_config_led.brightness);
      break;
    }
    case SPI_CFG_SECTION_LED: {
      spi_cfg_led_t l;
      memcpy(&l, job->body, sizeof(l));
      g_config_led.brightness = l.brightness;
      error = tos_config_save(TOS_PATH_CONFIG_LED, "led");
      led_set_signal_config(g_config_led.info_color,
                            g_config_led.warning_color,
                            g_config_led.error_color,
                            g_config_led.brightness);
      break;
    }
    default:
      break;
  }

  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Configuration section %u applied and saved", job->section);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Configuration section %u save failed: %s", job->section, esp_err_to_name(error));
    led_signal_error();
  }
  free(job);
  atomic_store(&s_last_error, error);
  atomic_store(&s_is_pending, false);
}

static uint16_t section_size(uint8_t section) {
  switch (section) {
    case SPI_CFG_SECTION_CLOCK:
      return sizeof(uint64_t);
    case SPI_CFG_SECTION_CHARGE_LIMIT:
      return sizeof(uint16_t);
    case SPI_CFG_SECTION_DISPLAY:
      return sizeof(spi_cfg_display_t);
    case SPI_CFG_SECTION_HAPTIC_INTENSITY:
    case SPI_CFG_SECTION_UI_SOUND:
      return sizeof(uint8_t);
    case SPI_CFG_SECTION_SOUND:
      return sizeof(spi_cfg_sound_t);
    case SPI_CFG_SECTION_CONNECTIVITY:
      return sizeof(spi_cfg_connectivity_t);
    case SPI_CFG_SECTION_LED:
      return sizeof(spi_cfg_led_t);
    case SPI_CFG_SECTION_POWER:
      return sizeof(spi_cfg_power_t);
    case SPI_CFG_SECTION_LED_COLORS:
      return sizeof(spi_cfg_led_colors_t);
    default:
      return 0;
  }
}

static uint8_t do_get(uint8_t section, uint8_t *out, uint16_t out_cap, uint16_t *out_len) {
  switch (section) {
    case SPI_CFG_SECTION_CLOCK: {
      if (out_cap < sizeof(uint64_t))
        return SPI_STATUS_ERROR;
      uint64_t epoch = (uint64_t)sys_time_now();
      memcpy(out, &epoch, sizeof(epoch));
      *out_len = sizeof(epoch);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_CHARGE_LIMIT: {
      const uint16_t bytes = sizeof(uint16_t) * (1 + BATTERY_SERVICE_LIMIT_COUNT);
      if (out_cap < bytes)
        return SPI_STATUS_ERROR;
      uint16_t selected = battery_service_charge_limit();
      memcpy(out, &selected, sizeof(selected));
      for (uint32_t i = 0; i < BATTERY_SERVICE_LIMIT_COUNT; ++i) {
        uint16_t option = battery_service_charge_limit_option(i);
        memcpy(out + sizeof(uint16_t) * (i + 1), &option, sizeof(option));
      }
      *out_len = bytes;
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_DISPLAY: {
      if (out_cap < sizeof(spi_cfg_display_t))
        return SPI_STATUS_ERROR;
      spi_cfg_display_t d = {
          .brightness = (uint8_t)g_config_screen.brightness,
          .rotation = (uint8_t)g_config_screen.rotation,
          .auto_lock_seconds = (uint16_t)g_config_screen.auto_lock_seconds,
          .auto_dim = g_config_screen.auto_dim ? 1 : 0,
      };
      memcpy(out, &d, sizeof(d));
      *out_len = sizeof(d);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_HAPTIC_INTENSITY:
      if (out_cap < sizeof(uint8_t))
        return SPI_STATUS_ERROR;
      out[0] = g_config_system.vibration_intensity;
      *out_len = sizeof(uint8_t);
      return SPI_STATUS_OK;
    case SPI_CFG_SECTION_UI_SOUND:
      if (out_cap < sizeof(uint8_t))
        return SPI_STATUS_ERROR;
      out[0] = g_config_system.ui_sound_fx ? 1 : 0;
      *out_len = sizeof(uint8_t);
      return SPI_STATUS_OK;
    case SPI_CFG_SECTION_SOUND: {
      if (out_cap < sizeof(spi_cfg_sound_t))
        return SPI_STATUS_ERROR;
      spi_cfg_sound_t s = {
          .volume = (uint8_t)g_config_system.volume,
          .vibration = g_config_system.vibration ? 1 : 0,
      };
      memcpy(out, &s, sizeof(s));
      *out_len = sizeof(s);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_CONNECTIVITY: {
      if (out_cap < sizeof(spi_cfg_connectivity_t))
        return SPI_STATUS_ERROR;
      spi_cfg_connectivity_t c = {
          .wifi_enabled = g_config_wifi.enabled ? 1 : 0,
          .ble_enabled = g_config_ble.enabled ? 1 : 0,
      };
      memcpy(out, &c, sizeof(c));
      *out_len = sizeof(c);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_LED_COLORS: {
      if (out_cap < sizeof(spi_cfg_led_colors_t))
        return SPI_STATUS_ERROR;
      spi_cfg_led_colors_t colors = {.info = g_config_led.info_color,
                                     .warning = g_config_led.warning_color,
                                     .error = g_config_led.error_color};
      memcpy(out, &colors, sizeof(colors));
      *out_len = sizeof(colors);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_POWER: {
      if (out_cap < sizeof(spi_cfg_power_t))
        return SPI_STATUS_ERROR;
      spi_cfg_power_t power = {.battery_saver = g_config_system.power_saving ? 1 : 0};
      memcpy(out, &power, sizeof(power));
      *out_len = sizeof(power);
      return SPI_STATUS_OK;
    }
    case SPI_CFG_SECTION_LED: {
      if (out_cap < sizeof(spi_cfg_led_t))
        return SPI_STATUS_ERROR;
      spi_cfg_led_t l = {.brightness = (uint8_t)g_config_led.brightness};
      memcpy(out, &l, sizeof(l));
      *out_len = sizeof(l);
      return SPI_STATUS_OK;
    }
    default:
      return SPI_STATUS_INVALID_ARG;
  }
}

static uint8_t do_set(uint8_t section, const uint8_t *body, uint16_t blen) {
  uint16_t need = section_size(section);
  if (body == NULL || need == 0 || blen != need || need > CFG_BODY_MAX)
    return SPI_STATUS_INVALID_ARG;

  switch (section) {
    case SPI_CFG_SECTION_CLOCK: {
      uint64_t epoch;
      memcpy(&epoch, body, sizeof(epoch));
      if (epoch < CFG_CLOCK_MIN || epoch > CFG_CLOCK_MAX)
        return SPI_STATUS_INVALID_ARG;
      break;
    }
    case SPI_CFG_SECTION_CHARGE_LIMIT: {
      uint16_t limit;
      memcpy(&limit, body, sizeof(limit));
      bool is_valid = false;
      for (uint32_t i = 0; i < BATTERY_SERVICE_LIMIT_COUNT; ++i)
        is_valid |= limit == battery_service_charge_limit_option(i);
      if (!is_valid)
        return SPI_STATUS_INVALID_ARG;
      break;
    }
    case SPI_CFG_SECTION_DISPLAY: {
      spi_cfg_display_t display;
      memcpy(&display, body, sizeof(display));
      if (display.brightness > CFG_PERCENT_MAX ||
          (display.rotation != ROTATION_PORTRAIT && display.rotation != ROTATION_LANDSCAPE) ||
          display.auto_dim > 1)
        return SPI_STATUS_INVALID_ARG;
      break;
    }
    case SPI_CFG_SECTION_HAPTIC_INTENSITY:
      if (body[0] < CFG_HAPTIC_MIN || body[0] > CFG_PERCENT_MAX)
        return SPI_STATUS_INVALID_ARG;
      break;
    case SPI_CFG_SECTION_SOUND:
      if (body[0] > CFG_PERCENT_MAX || body[1] > 1)
        return SPI_STATUS_INVALID_ARG;
      break;
    case SPI_CFG_SECTION_CONNECTIVITY:
      if (body[0] > 1 || body[1] > 1)
        return SPI_STATUS_INVALID_ARG;
      break;
    case SPI_CFG_SECTION_LED_COLORS: {
      spi_cfg_led_colors_t colors;
      memcpy(&colors, body, sizeof(colors));
      if (colors.info > CFG_RGB_MAX || colors.warning > CFG_RGB_MAX || colors.error > CFG_RGB_MAX)
        return SPI_STATUS_INVALID_ARG;
      break;
    }
    case SPI_CFG_SECTION_UI_SOUND:
    case SPI_CFG_SECTION_POWER:
      if (body[0] > 1)
        return SPI_STATUS_INVALID_ARG;
      break;
    case SPI_CFG_SECTION_LED:
      if (body[0] > CFG_PERCENT_MAX)
        return SPI_STATUS_INVALID_ARG;
      break;
    default:
      return SPI_STATUS_INVALID_ARG;
  }

  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_is_pending, &expected, true))
    return SPI_STATUS_BUSY;
  cfg_job_t *job = malloc(sizeof(cfg_job_t));
  if (job == NULL) {
    atomic_store(&s_is_pending, false);
    ESP_LOGE(TAG, "config job alloc failed");
    return SPI_STATUS_ERROR;
  }
  job->section = section;
  memset(job->body, 0, sizeof(job->body));
  memcpy(job->body, body, need);

  if (!ui_acquire()) {
    free(job);
    atomic_store(&s_is_pending, false);
    return SPI_STATUS_BUSY;
  }
  if (++s_ticket == 0)
    ++s_ticket;
  atomic_store(&s_last_error, ESP_OK);
  lv_result_t result = lv_async_call(config_apply_cb, job);
  ui_release();
  if (result != LV_RESULT_OK) {
    ESP_LOGE(TAG, "Cannot schedule configuration update");
    free(job);
    atomic_store(&s_is_pending, false);
    return SPI_STATUS_ERROR;
  }
  return SPI_STATUS_OK;
}

uint8_t host_config_handle(uint16_t cmd,
                           const uint8_t *payload,
                           uint16_t plen,
                           uint8_t *out_data,
                           uint16_t out_cap,
                           uint16_t *out_len) {
  if (out_len != NULL)
    *out_len = 0;
  if (cmd == SPI_ID_SYSTEM_CONFIG_STATUS) {
    if (payload == NULL || plen != sizeof(s_ticket) || out_data == NULL || out_len == NULL ||
        out_cap < CFG_STATUS_SIZE)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_INVALID_ARG;
    bool is_pending = atomic_load(&s_is_pending);
    int32_t error = is_pending ? ESP_OK : atomic_load(&s_last_error);
    out_data[0] = is_pending ? 1 : 0;
    memcpy(out_data + 1, &error, sizeof(error));
    *out_len = CFG_STATUS_SIZE;
    return SPI_STATUS_OK;
  }
  if (payload == NULL || plen < 1)
    return SPI_STATUS_INVALID_ARG;

  if (cmd == SPI_ID_SYSTEM_CONFIG_GET) {
    if (plen != 1 || out_data == NULL || out_len == NULL)
      return SPI_STATUS_INVALID_ARG;
    if (!ui_acquire())
      return SPI_STATUS_BUSY;
    uint8_t status = do_get(payload[0], out_data, out_cap, out_len);
    ui_release();
    return status;
  }
  if (cmd == SPI_ID_SYSTEM_CONFIG_SET) {
    if (out_data == NULL || out_len == NULL || out_cap < sizeof(s_ticket))
      return SPI_STATUS_INVALID_ARG;
    uint8_t status = do_set(payload[0], payload + 1, (uint16_t)(plen - 1));
    if (status == SPI_STATUS_OK) {
      memcpy(out_data, &s_ticket, sizeof(s_ticket));
      *out_len = sizeof(s_ticket);
    }
    return status;
  }
  return SPI_STATUS_UNSUPPORTED;
}
