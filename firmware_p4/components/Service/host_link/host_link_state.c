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

// P4-local device state, settings (toggles), and raw console execution for the
// companion host link. Device state aggregates cached battery state, the
// firmware versions (P4 local + C5 over SPI), and connection state. Console
// exec runs a line through esp_console and streams the captured stdout back as
// console-output LOG frames.

#include "host_link_state.h"
#include "esp_attr.h"

#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_log.h"
#include "nvs.h"

#include "battery_service.h"
#include "host_link.h"
#include "ota_version.h"
#include "spi_bridge.h"
#include "spi_protocol.h"

static const char *TAG = "HOST_LINK_STATE";

#define HL_NVS_NAMESPACE          "hostlink"
#define HL_NVS_CONSOLE_KEY        "cons_exec"
#define HL_NVS_LOGBLE_KEY         "log_ble"
#define STATE_BATTERY_UNKNOWN     UINT8_MAX
#define STATE_BATTERY_MAX_PERCENT 100
#define STATE_VERSION_MAX         32
#define STATE_CONSOLE_LINE        256
#define STATE_CONSOLE_CAPBUF      8192
#define STATE_CONSOLE_LOG_CHUNK   200
#define STATE_CONSOLE_RESULT_TEXT 128
#define STATE_CONSOLE_SPI_MS      3000

static __thread bool s_console_capturing = false;
static bool s_console_exec_enabled = true;
static bool s_log_over_ble_enabled = true;

esp_err_t host_link_state_init(void) {
  nvs_handle_t h;
  if (nvs_open(HL_NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
    return ESP_OK; // keep defaults if NVS unavailable
  }
  uint8_t v;
  if (nvs_get_u8(h, HL_NVS_CONSOLE_KEY, &v) == ESP_OK)
    s_console_exec_enabled = (v != 0);
  if (nvs_get_u8(h, HL_NVS_LOGBLE_KEY, &v) == ESP_OK)
    s_log_over_ble_enabled = (v != 0);
  nvs_close(h);
  return ESP_OK;
}

bool host_link_console_is_capturing(void) {
  return s_console_capturing;
}

bool host_settings_console_exec_enabled(void) {
  return s_console_exec_enabled;
}

bool host_settings_log_over_ble_enabled(void) {
  return s_log_over_ble_enabled;
}

static void persist_settings(void) {
  nvs_handle_t h;
  if (nvs_open(HL_NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK)
    return;
  nvs_set_u8(h, HL_NVS_CONSOLE_KEY, s_console_exec_enabled ? 1 : 0);
  nvs_set_u8(h, HL_NVS_LOGBLE_KEY, s_log_over_ble_enabled ? 1 : 0);
  nvs_commit(h);
  nvs_close(h);
}

// DeviceStatus = [battery_pct u8][charging u8][app_connected u8]
//                [ver_p4_len u8][ver_p4][ver_c5_len u8][ver_c5]
static uint8_t do_device_state(uint8_t *out, uint16_t cap, uint16_t *out_len) {
  battery_snapshot_t battery = {0};
  bool is_valid = battery_service_get(&battery);
  uint8_t pct = STATE_BATTERY_UNKNOWN;
  if (is_valid && battery.soc >= 0 && battery.soc <= STATE_BATTERY_MAX_PERCENT)
    pct = (uint8_t)battery.soc;
  uint8_t charging = is_valid && battery.charging ? 1 : 0;

  const char *ver_p4 = FIRMWARE_VERSION;
  size_t p4_full = strlen(ver_p4);
  uint8_t p4_len = (uint8_t)((p4_full < STATE_VERSION_MAX) ? p4_full : (STATE_VERSION_MAX - 1));

  char ver_c5[STATE_VERSION_MAX] = {0};
  uint8_t c5_len = 0;
  spi_header_t resp;
  uint8_t resp_buf[SPI_MAX_PAYLOAD];
  if (spi_bridge_send_command(
          SPI_ID_SYSTEM_VERSION, NULL, 0, &resp, resp_buf, sizeof(resp_buf), 1000) == ESP_OK) {
    c5_len = (resp.length < STATE_VERSION_MAX) ? resp.length : (STATE_VERSION_MAX - 1);
    memcpy(ver_c5, resp_buf, c5_len);
  }

  uint16_t need = (uint16_t)(3 + 1 + p4_len + 1 + c5_len);
  if (need > cap)
    return SPI_STATUS_ERROR;

  uint16_t off = 0;
  out[off++] = pct;
  out[off++] = charging;
  out[off++] = 1; // app_connected: replying implies a live companion session
  out[off++] = p4_len;
  memcpy(out + off, ver_p4, p4_len);
  off += p4_len;
  out[off++] = c5_len;
  memcpy(out + off, ver_c5, c5_len);
  off += c5_len;
  *out_len = off;
  return SPI_STATUS_OK;
}

static uint8_t do_console_exec(const uint8_t *payload, uint16_t plen) {
  if (!s_console_exec_enabled)
    return SPI_STATUS_UNSUPPORTED;
  if (payload == NULL || plen == 0 || plen >= STATE_CONSOLE_LINE ||
      memchr(payload, '\0', plen) != NULL)
    return SPI_STATUS_INVALID_ARG;

  char line[STATE_CONSOLE_LINE];
  memcpy(line, payload, plen);
  line[plen] = '\0';

  EXT_RAM_BSS_ATTR static char s_capture[STATE_CONSOLE_CAPBUF];
  FILE *capture = fmemopen(s_capture, sizeof(s_capture), "w");
  if (capture == NULL) {
    const char *message = "Console capture unavailable; command was not executed.\n";
    host_link_emit_console(message, strlen(message));
    return SPI_STATUS_ERROR;
  }
  if (setvbuf(capture, NULL, _IONBF, 0) != 0) {
    fclose(capture);
    const char *message = "Console capture initialization failed; command was not executed.\n";
    host_link_emit_console(message, strlen(message));
    return SPI_STATUS_ERROR;
  }

  FILE *saved_stdout = stdout;
  stdout = capture;
  s_console_capturing = true;
  int command_result = 0;
  esp_err_t error = esp_console_run(line, &command_result);
  bool has_capture_error = fflush(capture) != 0 || ferror(capture) != 0;
  long position = ftell(capture);
  stdout = saved_stdout;
  s_console_capturing = false;
  if (fclose(capture) != 0)
    has_capture_error = true;

  size_t length = position > 0 ? (size_t)position : 0;
  if (position < 0)
    has_capture_error = true;
  if (length >= sizeof(s_capture)) {
    length = sizeof(s_capture) - 1;
    has_capture_error = true;
  }
  for (size_t offset = 0; offset < length;) {
    size_t chunk = length - offset;
    if (chunk > STATE_CONSOLE_LOG_CHUNK)
      chunk = STATE_CONSOLE_LOG_CHUNK;
    host_link_emit_console(s_capture + offset, chunk);
    offset += chunk;
  }

  uint8_t status = SPI_STATUS_OK;
  if (error != ESP_OK) {
    char message[STATE_CONSOLE_RESULT_TEXT];
    snprintf(message,
             sizeof(message),
             error == ESP_ERR_TIMEOUT ? "Console busy; command was not executed: %s.\n"
                                      : "Console could not execute command: %s.\n",
             esp_err_to_name(error));
    host_link_emit_console(message, strlen(message));
    status = error == ESP_ERR_NOT_FOUND     ? SPI_STATUS_NOT_FOUND
             : error == ESP_ERR_INVALID_ARG ? SPI_STATUS_INVALID_ARG
             : error == ESP_ERR_TIMEOUT     ? SPI_STATUS_BUSY
                                            : SPI_STATUS_ERROR;
  } else if (command_result != 0) {
    char message[STATE_CONSOLE_RESULT_TEXT];
    snprintf(message, sizeof(message), "Console command exited with status %d.\n", command_result);
    host_link_emit_console(message, strlen(message));
    status = SPI_STATUS_ERROR;
  }
  if (has_capture_error) {
    const char *message = "Console output incomplete (capture limit or I/O error); command may "
                          "have executed. Do not repeat a state-changing command blindly.\n";
    host_link_emit_console(message, strlen(message));
    if (status == SPI_STATUS_OK)
      status = SPI_STATUS_ERROR;
  }
  return status;
}

uint8_t host_state_handle(uint16_t cmd,
                          const uint8_t *payload,
                          uint16_t plen,
                          uint8_t *out_data,
                          uint16_t out_cap,
                          uint16_t *out_len) {
  *out_len = 0;

  switch (cmd) {
    case SPI_ID_SYSTEM_DEVICE_STATE:
      return do_device_state(out_data, out_cap, out_len);

    case SPI_ID_SYSTEM_CONSOLE_EXEC:
      return do_console_exec(payload, plen);

    case SPI_ID_SYSTEM_GET_SETTINGS:
      if (out_cap < 2)
        return SPI_STATUS_ERROR;
      out_data[0] = s_console_exec_enabled ? 1 : 0;
      out_data[1] = s_log_over_ble_enabled ? 1 : 0;
      *out_len = 2;
      return SPI_STATUS_OK;

    case SPI_ID_SYSTEM_SET_SETTINGS:
      if (payload == NULL || plen < 2)
        return SPI_STATUS_INVALID_ARG;
      s_console_exec_enabled = (payload[0] != 0);
      s_log_over_ble_enabled = (payload[1] != 0);
      persist_settings();
      if (out_cap >= 2) {
        out_data[0] = s_console_exec_enabled ? 1 : 0;
        out_data[1] = s_log_over_ble_enabled ? 1 : 0;
        *out_len = 2;
      }
      ESP_LOGI(TAG,
               "Settings: console_exec=%d log_over_ble=%d",
               s_console_exec_enabled,
               s_log_over_ble_enabled);
      return SPI_STATUS_OK;

    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}
