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

#include "host_link_badusb.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "bad_ble.h"
#include "bad_usb.h"
#include "hid_hal.h"
#include "tusb_desc.h"
#include "ducky_parser.h"
#include "spi_protocol.h"
#include "host_link.h"

static const char *TAG = "HOST_BADUSB";

#define BADUSB_PATH_MAX        160
#define BADUSB_ASSETS_PREFIX   "/assets/"
#define BADUSB_TASK_STACK      4096
#define BADUSB_TASK_PRIORITY   SYS_PRIO_SERVICE_HI
#define BADUSB_TASK_CORE       SYS_CORE_RADIO
#define BADUSB_CLEANUP_POLL_MS 100

#define BADUSB_MOUSE_POLL_MS       20
#define BADUSB_MOUSE_IDLE_US       60000000LL
#define BADUSB_MOUSE_PACKET_SIZE   4
#define BADUSB_MOUSE_MOVE          1
#define BADUSB_MOUSE_CLICK         2
#define BADUSB_MOUSE_SCROLL        3
#define BADUSB_KEY_PRESS           4
#define BADUSB_KEY_PACKET_SIZE     2
#define BADUSB_KEY_FIRST           4
#define BADUSB_KEY_LAST            0x73
#define BADUSB_MOUSE_BUTTON_MASK   7
#define BADUSB_MOUSE_INVALID_DELTA 0x80
#define BADUSB_BYTE_BITS           8
#define BADUSB_CONFIG_PREFIX_SIZE  2

#define BADUSB_TARGET_USB 0x00
#define BADUSB_TARGET_BLE 0x01

static atomic_bool s_busy;
static atomic_bool s_abort;
static atomic_bool s_mouse_ready;
static atomic_uint_least32_t s_mouse_report;
static bool s_is_mouse;
static atomic_int s_last_error;
static bool s_use_ble = false;
static ducky_layout_t s_layout = DUCKY_LAYOUT_US;
static TaskHandle_t s_task = NULL;
static char s_path[BADUSB_PATH_MAX];

static bool badusb_should_abort(void) {
  return s_abort;
}

static esp_err_t run_current_path(void) {
  if (strncmp(s_path, BADUSB_ASSETS_PREFIX, strlen(BADUSB_ASSETS_PREFIX)) == 0)
    return ducky_run_from_assets(s_path + strlen(BADUSB_ASSETS_PREFIX));
  else
    return ducky_run_from_sdcard(s_path);
}

static void run_mouse(void) {
  int64_t last_input = esp_timer_get_time();
  atomic_store(&s_mouse_ready, true);
  while (!atomic_load(&s_abort)) {
    uint32_t report = atomic_exchange(&s_mouse_report, 0);
    uint8_t action = (uint8_t)report;
    int8_t x = (int8_t)(report >> BADUSB_BYTE_BITS);
    int8_t y = (int8_t)(report >> (BADUSB_BYTE_BITS * 2));
    if (report != 0) {
      last_input = esp_timer_get_time();
      if (action == BADUSB_MOUSE_MOVE)
        hid_hal_mouse_move(x, y);
      else if (action == BADUSB_MOUSE_CLICK)
        hid_hal_mouse_click((uint8_t)x);
      else if (action == BADUSB_MOUSE_SCROLL)
        hid_hal_mouse_scroll(x);
      else if (action == BADUSB_KEY_PRESS)
        hid_hal_press_key((uint8_t)x, (uint8_t)y);
    }
    if (esp_timer_get_time() - last_input >= BADUSB_MOUSE_IDLE_US) {
      atomic_store(&s_abort, true);
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(BADUSB_MOUSE_POLL_MS));
  }
  atomic_store(&s_mouse_ready, false);
  atomic_store(&s_mouse_report, 0);
  hid_hal_mouse_move(0, 0);
}

static void badusb_run_task(void *arg) {
  (void)arg;

  ducky_set_abort_callback(badusb_should_abort);
  ducky_set_layout(s_layout);

  bool was_native = s_use_ble ? false : usb_mux_is_native();
  esp_err_t error = s_use_ble ? bad_ble_init() : bad_usb_init();
  atomic_store(&s_last_error, error);
  if (error == ESP_OK) {
    ducky_set_output_mode(s_use_ble ? DUCKY_OUTPUT_BLUETOOTH : DUCKY_OUTPUT_USB);
    if (!s_use_ble) {
      error = usb_mux_set_native(true);
      atomic_store(&s_last_error, error);
    }
    bool is_connected =
        error == ESP_OK && (s_use_ble ? bad_ble_wait_for_connection_ex(badusb_should_abort)
                                      : bad_usb_wait_for_connection_ex(badusb_should_abort));
    if (is_connected && !atomic_load(&s_abort)) {
      if (s_is_mouse)
        run_mouse();
      else
        atomic_store(&s_last_error, run_current_path());
    }
    do {
      error = s_use_ble ? bad_ble_deinit() : bad_usb_deinit();
      if (error != ESP_OK) {
        atomic_store(&s_last_error, error);
        vTaskDelay(pdMS_TO_TICKS(BADUSB_CLEANUP_POLL_MS));
      }
    } while (error != ESP_OK);
    if (!s_use_ble && !was_native) {
      do {
        error = usb_mux_set_native(false);
        if (error != ESP_OK) {
          atomic_store(&s_last_error, error);
          vTaskDelay(pdMS_TO_TICKS(BADUSB_CLEANUP_POLL_MS));
        }
      } while (error != ESP_OK);
    }
  }

  ducky_set_abort_callback(NULL);
  ESP_LOGI(TAG, "run finished: %s", s_path);
  s_task = NULL;
  atomic_store(&s_busy, false);
  vTaskDelete(NULL);
}

uint8_t host_badusb_handle(uint16_t cmd,
                           const uint8_t *payload,
                           uint16_t plen,
                           uint8_t *out_data,
                           uint16_t out_cap,
                           uint16_t *out_len) {
  if (out_len != NULL)
    *out_len = 0;

  switch (SPI_CMD_OP(cmd)) {
    case SPI_CMD_OP(SPI_ID_BADUSB_RUN):
    case SPI_CMD_OP(SPI_ID_BADUSB_RUN_CONFIGURED):
    case SPI_CMD_OP(SPI_ID_BADUSB_MOUSE_START): {
      if (s_busy)
        return SPI_STATUS_BUSY;
      if (payload == NULL || plen == 0)
        return SPI_STATUS_INVALID_ARG;

      s_is_mouse = cmd == SPI_ID_BADUSB_MOUSE_START;
      if (s_is_mouse && (plen != 1 || payload[0] > BADUSB_TARGET_BLE))
        return SPI_STATUS_INVALID_ARG;
      const uint8_t *path_bytes = payload;
      uint16_t path_plen = plen;
      s_use_ble = false;
      s_layout = DUCKY_LAYOUT_US;
      if (cmd == SPI_ID_BADUSB_RUN_CONFIGURED) {
        if (plen <= BADUSB_CONFIG_PREFIX_SIZE || payload[0] > BADUSB_TARGET_BLE ||
            payload[1] >= DUCKY_LAYOUT_COUNT)
          return SPI_STATUS_INVALID_ARG;
        s_use_ble = payload[0] == BADUSB_TARGET_BLE;
        s_layout = (ducky_layout_t)payload[1];
        path_bytes = payload + BADUSB_CONFIG_PREFIX_SIZE;
        path_plen = (uint16_t)(plen - BADUSB_CONFIG_PREFIX_SIZE);
      } else if (payload[0] <= BADUSB_TARGET_BLE) {
        s_use_ble = (payload[0] == BADUSB_TARGET_BLE);
        path_bytes = payload + 1;
        path_plen = (uint16_t)(plen - 1);
      }
      if (!s_is_mouse && (path_plen == 0 || path_plen >= sizeof(s_path) ||
                          memchr(path_bytes, 0, path_plen) != NULL))
        return SPI_STATUS_INVALID_ARG;
      if (s_use_ble && host_link_is_ble_transport())
        return SPI_STATUS_BUSY;

      uint16_t n = path_plen < sizeof(s_path) - 1 ? path_plen : (uint16_t)(sizeof(s_path) - 1);
      memcpy(s_path, path_bytes, n);
      s_path[n] = '\0';
      if (!s_is_mouse &&
          (strstr(s_path, "..") != NULL ||
           (strncmp(s_path, "/sdcard/", sizeof("/sdcard/") - 1) != 0 &&
            strncmp(s_path, BADUSB_ASSETS_PREFIX, sizeof(BADUSB_ASSETS_PREFIX) - 1) != 0)))
        return SPI_STATUS_INVALID_ARG;

      atomic_store(&s_mouse_ready, false);
      atomic_store(&s_mouse_report, 0);
      s_abort = false;
      atomic_store(&s_last_error, ESP_OK);
      s_busy = true;
      if (xTaskCreatePinnedToCore(badusb_run_task,
                                  "badusb_hl",
                                  BADUSB_TASK_STACK,
                                  NULL,
                                  BADUSB_TASK_PRIORITY,
                                  &s_task,
                                  BADUSB_TASK_CORE) != pdPASS) {
        s_busy = false;
        atomic_store(&s_last_error, ESP_ERR_NO_MEM);
        ESP_LOGE(TAG, "Cannot create script worker");
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_CMD_OP(SPI_ID_BADUSB_MOUSE_INPUT): {
      if (payload == NULL || plen != BADUSB_MOUSE_PACKET_SIZE || payload[3] != 0 ||
          payload[0] < BADUSB_MOUSE_MOVE || payload[0] > BADUSB_MOUSE_SCROLL ||
          payload[1] == BADUSB_MOUSE_INVALID_DELTA || payload[2] == BADUSB_MOUSE_INVALID_DELTA ||
          (payload[0] != BADUSB_MOUSE_MOVE && payload[2] != 0) ||
          (payload[0] == BADUSB_MOUSE_CLICK &&
           (payload[1] == 0 || (payload[1] & ~BADUSB_MOUSE_BUTTON_MASK) != 0)))
        return SPI_STATUS_INVALID_ARG;
      if (!atomic_load(&s_busy) || !s_is_mouse || !atomic_load(&s_mouse_ready) ||
          atomic_load(&s_abort))
        return SPI_STATUS_BUSY;
      uint_least32_t report = 0;
      memcpy(&report, payload, BADUSB_MOUSE_PACKET_SIZE);
      uint_least32_t expected = 0;
      return atomic_compare_exchange_strong(&s_mouse_report, &expected, report) ? SPI_STATUS_OK
                                                                                : SPI_STATUS_BUSY;
    }
    case SPI_CMD_OP(SPI_ID_BADUSB_KEY_INPUT): {
      if (payload == NULL || plen != BADUSB_KEY_PACKET_SIZE ||
          (payload[0] != 0 && (payload[0] < BADUSB_KEY_FIRST || payload[0] > BADUSB_KEY_LAST)))
        return SPI_STATUS_INVALID_ARG;
      if (!atomic_load(&s_busy) || !s_is_mouse || !atomic_load(&s_mouse_ready) ||
          atomic_load(&s_abort))
        return SPI_STATUS_BUSY;
      uint_least32_t report = BADUSB_KEY_PRESS | ((uint_least32_t)payload[0] << BADUSB_BYTE_BITS) |
                              ((uint_least32_t)payload[1] << (BADUSB_BYTE_BITS * 2));
      uint_least32_t expected = 0;
      return atomic_compare_exchange_strong(&s_mouse_report, &expected, report) ? SPI_STATUS_OK
                                                                                : SPI_STATUS_BUSY;
    }
    case SPI_CMD_OP(SPI_ID_BADUSB_MOUSE_STATUS):
      if (plen != 0 || out_data == NULL || out_cap < 1 || out_len == NULL)
        return SPI_STATUS_INVALID_ARG;
      out_data[0] = !atomic_load(&s_busy)                                   ? 0
                    : !s_is_mouse                                           ? 3
                    : atomic_load(&s_mouse_ready) && !atomic_load(&s_abort) ? 2
                                                                            : 1;
      *out_len = 1;
      return SPI_STATUS_OK;

    case SPI_CMD_OP(SPI_ID_BADUSB_ABORT):
      host_badusb_stop();
      return SPI_STATUS_OK;

    case SPI_CMD_OP(SPI_ID_BADUSB_STATUS):
      if (out_data == NULL || out_cap < 1)
        return SPI_STATUS_ERROR;
      out_data[0] = s_busy ? 1 : 0;
      if (out_len != NULL)
        *out_len = 1;
      if (out_cap >= 6) {
        uint32_t error = (uint32_t)atomic_load(&s_last_error);
        memcpy(out_data + 1, &error, sizeof(error));
        out_data[5] = atomic_load(&s_abort);
        if (out_len != NULL)
          *out_len = 6;
      }
      return SPI_STATUS_OK;

    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

void host_badusb_stop(void) {
  if (!atomic_load(&s_busy))
    return;
  atomic_store(&s_abort, true);
  ducky_abort();
}

bool host_badusb_is_active(void) {
  return atomic_load(&s_busy);
}
