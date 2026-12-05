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

#include "wardrive_usb.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "battery_service.h"
#include "bq25896.h"
#include "husb320.h"
#include "tusb_desc.h"
#include "led_control.h"
#define GPS_POLL_US            100000LL
#define GPS_POWER_POLL_US      1000000LL
#define GPS_ROLE_SETTLE_US     2000000LL
#define GPS_CC_RETRY_US        500000LL
#define GPS_ENUMERATE_US       15000000LL
#define GPS_BATTERY_MAX_AGE_US 5000000LL
static const char *TAG = "WARD_USB";
static wardrive_usb_status_t s_status;
static bool s_claimed, s_role, s_host, s_routed, s_powered;
static int64_t s_next_poll, s_next_power, s_deadline, s_cc_deadline;
static int64_t s_enumeration_deadline;
static uint32_t s_cc_timeouts;
static void state(wardrive_usb_state_t value, esp_err_t err, const char *detail) {
  s_status.state = value;
  s_status.error = err;
  snprintf(s_status.detail, sizeof(s_status.detail), "%s", detail);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "state=%u %s: %s", value, esp_err_to_name(err), detail);
    led_signal_error();
  } else
    ESP_LOGI(TAG, "state=%u %s", value, detail);
  if (err == ESP_OK && value == WARD_USB_NMEA)
    led_signal_info();
}
static void fail(esp_err_t err, const char *stage) {
  char detail[64];
  snprintf(detail, sizeof(detail), "%s: %s", stage, esp_err_to_name(err));
  state(WARD_USB_ERROR, err, detail);
}
esp_err_t wardrive_usb_start(void) {
  if (s_claimed)
    return ESP_ERR_INVALID_STATE;
  memset(&s_status, 0, sizeof(s_status));
  s_claimed = busb_host_claim();
  if (!s_claimed) {
    fail(ESP_ERR_INVALID_STATE, "USB ocupado");
    return ESP_ERR_INVALID_STATE;
  }
  s_next_poll = s_next_power = 0;
  s_cc_deadline = 0;
  s_cc_timeouts = 0;
  s_enumeration_deadline = 0;
  state(WARD_USB_UNPLUG, ESP_OK, "Retire o cabo do Mac e conecte o GPS");
  return ESP_OK;
}
esp_err_t wardrive_usb_stop(void) {
  esp_err_t err;
  if (s_role) {
    err = bq25896_host_power(false);
    if (err != ESP_OK)
      return err;
    s_powered = false;
  }
  if (s_host) {
    err = usb_gps_stop();
    if (err != ESP_OK)
      return err;
    s_host = false;
  }
  if (s_routed) {
    err = usb_mux_set_host(false);
    if (err != ESP_OK)
      return err;
    s_routed = false;
  }
  if (s_role) {
    err = husb320_set_host_mode(false);
    if (err != ESP_OK)
      return err;
    s_role = false;
  }
  if (s_claimed)
    busb_host_release();
  s_claimed = false;
  return ESP_OK;
}
void wardrive_usb_poll(wardrive_usb_status_t *out) {
  int64_t now = esp_timer_get_time();
  if (now < s_next_poll) {
    *out = s_status;
    return;
  }
  s_next_poll = now + GPS_POLL_US;
  esp_err_t err = ESP_OK;
  if (s_status.state == WARD_USB_ERROR) {
    // Keep ownership until callbacks are drained; failed startup must not leak the PHY.
    (void)wardrive_usb_stop();
    *out = s_status;
    return;
  }
  if (s_status.state == WARD_USB_UNPLUG) {
    battery_snapshot_t battery;
    if (battery_service_get(&battery) && battery.valid && !battery.vbus_present) {
      state(WARD_USB_SOURCE, ESP_OK, "Preparando USB-C");
      s_deadline = now + GPS_ROLE_SETTLE_US;
    }
  } else if (s_status.state == WARD_USB_SOURCE) {
    err = husb320_set_host_mode(true);
    s_role = husb320_host_mode();
    if (err == ESP_OK) {
      s_host = true; // Include partially installed USB resources in cleanup.
      err = usb_gps_start();
      if (err == ESP_OK) {
        state(WARD_USB_ROUTE, ESP_OK, "Conectando USB");
        s_deadline = now + GPS_ROLE_SETTLE_US;
      } else
        fail(err, "Driver USB");
    } else if (err != ESP_ERR_INVALID_STATE || now >= s_deadline)
      fail(err, "USB-C");
  } else if (s_status.state == WARD_USB_ROUTE) {
    s_routed = true; // Also restore after a partially completed C5 mux transaction.
    err = usb_mux_set_host(true);
    if (err == ESP_OK)
      state(WARD_USB_WAIT, ESP_OK, "Conecte o GPS USB");
    else if (err != ESP_ERR_INVALID_STATE || now >= s_deadline)
      fail(err, "Rota USB");
  } else if (s_status.state == WARD_USB_WAIT || s_status.state == WARD_USB_NMEA) {
    s_status.native_route = usb_mux_is_native();
    if (!s_status.native_route) {
      fail(ESP_ERR_INVALID_STATE, "Rota USB mudou");
      goto done;
    }
    bool attached = false;
    err = husb320_host_attached(&attached);
    bool cc_pending = err == ESP_ERR_TIMEOUT;
    if (cc_pending) {
      // The shared I2C bus can be busy; an unread sample is not a physical detach.
      if (!s_cc_deadline) {
        s_cc_deadline = now + GPS_CC_RETRY_US;
        ESP_LOGW(TAG, "Type-C status timeout; retrying for 500 ms (power=%u)", s_powered);
      }
      s_cc_timeouts++;
      if (now >= s_cc_deadline) {
        fail(err, "Conector USB-C");
        goto done;
      }
    } else if (err != ESP_OK) {
      fail(err, "Conector USB-C");
      goto done;
    } else if (s_cc_deadline) {
      ESP_LOGI(TAG, "Type-C status recovered (%lu total timeouts)", (unsigned long)s_cc_timeouts);
      s_cc_deadline = 0;
    }
    if (!cc_pending)
      s_status.attached = attached;
    if (!cc_pending && !attached && s_powered) {
      err = bq25896_host_power(false);
      if (err != ESP_OK) {
        fail(err, "Desligar 5V");
        goto done;
      }
      s_powered = false;
      s_enumeration_deadline = 0;
      state(WARD_USB_WAIT, ESP_OK, "Reconecte o GPS USB");
    }
    if (!cc_pending && attached && !s_powered) {
      err = bq25896_host_power_low_load(true);
      if (err != ESP_OK) {
        bq25896_telem_t battery = {0};
        (void)bq25896_read_telemetry(&battery);
        char detail[64];
        snprintf(detail,
                 sizeof(detail),
                 "5V: bateria %u mV / falha %02X",
                 battery.vbat_mv,
                 battery.fault_live);
        state(WARD_USB_ERROR, err, detail);
        goto done;
      }
      s_powered = true;
      s_enumeration_deadline = now + GPS_ENUMERATE_US;
      state(WARD_USB_WAIT, ESP_OK, "5V ligados; aguardando GPS no USB");
      s_next_power = now + GPS_POWER_POLL_US;
    }
    if (s_powered && now >= s_next_power) {
      battery_charge_snapshot_t battery = {0};
      if (!battery_service_get_charge(&battery) || !battery.valid || !battery.voltage_valid ||
          now - battery.sampled_at_us > GPS_BATTERY_MAX_AGE_US ||
          battery.battery_voltage_mv < BQ25896_LOW_POWER_STOP_MV || battery.charger.boost_fault ||
          battery.charger.thermal_regulation) {
        fail(ESP_ERR_INVALID_STATE, "Alimentacao GPS");
        goto done;
      }
      s_next_power = now + GPS_POWER_POLL_US;
    }
    err = usb_gps_poll();
    if (err != ESP_OK) {
      fail(err, "GPS USB");
      goto done;
    }
    usb_gps_status_t gps;
    usb_gps_get_status(&gps);
    s_status.generation = gps.generation;
    s_status.dropped = gps.dropped;
    if (gps.connected)
      s_enumeration_deadline = 0;
    if (!gps.connected && s_powered && s_enumeration_deadline && now >= s_enumeration_deadline) {
      fail(ESP_ERR_TIMEOUT, "GPS nao enumerou no USB");
      goto done;
    }
    if (gps.connected && s_status.state != WARD_USB_NMEA)
      state(WARD_USB_NMEA, ESP_OK, "u-blox 7 conectado");
    else if (!gps.connected && s_status.state == WARD_USB_NMEA) {
      s_enumeration_deadline = s_powered ? now + GPS_ENUMERATE_US : 0;
      state(WARD_USB_WAIT, ESP_OK, "Reconecte o GPS USB");
    }
  }
done:
  s_status.powered = s_powered;
  if (s_status.state == WARD_USB_ERROR) {
    s_status.generation++;
    (void)wardrive_usb_stop();
  }
  *out = s_status;
}
size_t wardrive_usb_read(uint8_t out[USB_GPS_BLOCK_BYTES], uint32_t *generation) {
  return s_host && s_status.state == WARD_USB_NMEA ? usb_gps_read(out, generation) : 0;
}
