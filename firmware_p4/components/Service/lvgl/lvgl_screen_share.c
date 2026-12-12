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

#include "lvgl_screen_share.h"

#include "companion_session.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "lvgl.h"

#include "host_link.h"
#include "lv_port_indev.h"
#include "lvgl_glue.h"
#include "spi_protocol.h"
#include "st7789.h"

static const char *TAG = "SCREEN_SHARE";

#define SS_FPS             12
#define SS_PERIOD_MS       (1000 / SS_FPS)
#define SS_MAX_DIMENSION   320
#define SS_PIXEL_BUDGET    3840
#define SS_STRIP_ROWS      8 // 240*8*2 = 3840 B + header < 4067 host cap
#define SS_LOCK_TIMEOUT_MS 200
// Snapshot rendering enters the same image decoders as the 16 KiB LVGL task.
#define SS_TASK_STACK (16 * 1024)

// Master enable. While false, START is rejected so the capture task never runs
// and no snapshot RAM is used.
static const bool s_enabled = true;

// Protect START/STOP versus the capture task. STOP never waits for the task or
// a transport write; the old task must finish before a new capture can start.
static portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_active = false;
static bool s_running = false;
static uint32_t s_generation = 0;

// Reused snapshot target: our own PSRAM buffer wrapped in an
// lv_draw_buf (LVGL's mem pool is far too small for a 150 KB frame).
static lv_draw_buf_t s_snap;
static uint8_t *s_snap_data = NULL;
static uint32_t s_stride = 0;
static uint16_t s_width;
static uint16_t s_height;

// One row-strip on the wire: header + RGB565 pixels.
EXT_RAM_BSS_ATTR static uint8_t s_strip[sizeof(spi_screen_strip_t) + SS_PIXEL_BUDGET];

static bool capture_is_active(uint32_t generation) {
  portENTER_CRITICAL(&s_state_lock);
  bool active = s_active && s_running && s_generation == generation;
  portEXIT_CRITICAL(&s_state_lock);
  return active;
}

static void capture_finished(void) {
  portENTER_CRITICAL(&s_state_lock);
  s_active = false;
  s_running = false;
  s_generation = 0;
  portEXIT_CRITICAL(&s_state_lock);
}

static void send_strips(uint32_t generation) {
  const uint8_t cat = SPI_CMD_CAT(SPI_ID_SCREEN_FRAME);
  const uint8_t op = SPI_CMD_OP(SPI_ID_SCREEN_FRAME);

  uint16_t strip_rows = SS_PIXEL_BUDGET / (s_width * 2);
  for (uint16_t y = 0; y < s_height; y += strip_rows) {
    if (!capture_is_active(generation))
      return;
    uint16_t rows = (y + strip_rows <= s_height) ? strip_rows : (uint16_t)(s_height - y);

    spi_screen_strip_t *hdr = (spi_screen_strip_t *)s_strip;
    hdr->y = y;
    hdr->rows = rows;
    hdr->width = s_width;

    uint8_t *dst = s_strip + sizeof(spi_screen_strip_t);
    for (uint16_t r = 0; r < rows; r++) {
      memcpy(dst + (size_t)r * s_width * 2,
             s_snap_data + (size_t)(y + r) * s_stride,
             (size_t)s_width * 2);
    }

    uint16_t len = (uint16_t)(sizeof(spi_screen_strip_t) + (size_t)rows * s_width * 2);
    host_link_emit_stream_generation(generation, cat, op, s_strip, len);
  }
}

static void capture_and_send(uint32_t generation) {
  // Snapshot must run under the LVGL lock (it walks the object tree). We render
  // into our private buffer, then release the lock before streaming (nothing
  // else touches s_snap_data, so the send needs no lock).
  if (!lvgl_glue_lock(SS_LOCK_TIMEOUT_MS)) {
    return;
  }
  bool ok = false;
  lv_obj_t *scr = lv_screen_active();
  if (scr != NULL && lv_obj_get_width(scr) == s_width && lv_obj_get_height(scr) == s_height) {
    ok = (lv_snapshot_take_to_draw_buf(scr, LV_COLOR_FORMAT_RGB565, &s_snap) == LV_RESULT_OK);
  }
  lvgl_glue_unlock();

  if (ok) {
    send_strips(generation);
  }
}

static void ss_task(void *arg) {
  // Immutable origin for every strip, even if a new HELLO arrives mid-frame.
  uint32_t generation = (uint32_t)(uintptr_t)arg;

  if (!lvgl_glue_lock(SS_LOCK_TIMEOUT_MS)) {
    capture_finished();
    vTaskDelete(NULL);
    return;
  }
  lv_obj_t *screen = lv_screen_active();
  s_width = screen == NULL ? 0 : lv_obj_get_width(screen);
  s_height = screen == NULL ? 0 : lv_obj_get_height(screen);
  lvgl_glue_unlock();
  if (s_width == 0 || s_height == 0 || s_width > SS_MAX_DIMENSION || s_height > SS_MAX_DIMENSION) {
    ESP_LOGE(TAG, "Unsupported screen geometry");
    capture_finished();
    vTaskDelete(NULL);
    return;
  }
  s_stride = lv_draw_buf_width_to_stride(s_width, LV_COLOR_FORMAT_RGB565);
  size_t data_size = (size_t)s_stride * s_height;
  s_snap_data = heap_caps_malloc(data_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_snap_data == NULL) {
    ESP_LOGE(TAG, "no memory for %u-byte snapshot buffer - screen share off", (unsigned)data_size);
    capture_finished();
    vTaskDelete(NULL);
    return;
  }
  if (lv_draw_buf_init(
          &s_snap, s_width, s_height, LV_COLOR_FORMAT_RGB565, s_stride, s_snap_data, data_size) !=
      LV_RESULT_OK) {
    heap_caps_free(s_snap_data);
    s_snap_data = NULL;
    ESP_LOGE(TAG, "Cannot initialize snapshot buffer");
    capture_finished();
    vTaskDelete(NULL);
    return;
  }

  ESP_LOGI(TAG,
           "screen share started (%dx%d @ %d fps, %u KB buffer)",
           s_width,
           s_height,
           SS_FPS,
           (unsigned)(data_size / 1024));

  while (capture_is_active(generation)) {
    capture_and_send(generation);
    vTaskDelay(pdMS_TO_TICKS(SS_PERIOD_MS));
  }

  heap_caps_free(s_snap_data);
  s_snap_data = NULL;
  capture_finished();
  ESP_LOGI(TAG,
           "screen share stopped (minimum stack free: %u bytes)",
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
  vTaskDelete(NULL);
}

static void inject_key(uint8_t screen_key) {
  uint32_t lv_key;
  switch (screen_key) {
    case SPI_SCREEN_KEY_UP:
      lv_key = LV_KEY_UP;
      break;
    case SPI_SCREEN_KEY_DOWN:
      lv_key = LV_KEY_DOWN;
      break;
    case SPI_SCREEN_KEY_LEFT:
      lv_key = LV_KEY_LEFT;
      break;
    case SPI_SCREEN_KEY_RIGHT:
      lv_key = LV_KEY_RIGHT;
      break;
    case SPI_SCREEN_KEY_OK:
      lv_key = LV_KEY_ENTER;
      break;
    case SPI_SCREEN_KEY_BACK:
      lv_key = LV_KEY_ESC;
      break;
    default:
      return;
  }
  lv_port_indev_inject(lv_key);
}

uint8_t lvgl_screen_share_handle(uint16_t cmd,
                                 const uint8_t *payload,
                                 uint16_t plen,
                                 uint8_t *out,
                                 size_t out_cap,
                                 uint16_t *out_len) {
  (void)out;
  (void)out_cap;
  if (out_len != NULL) {
    *out_len = 0;
  }

  switch (cmd) {
    case SPI_ID_SCREEN_START: {
      if (!s_enabled) {
        return SPI_STATUS_UNSUPPORTED; // temporarily disabled
      }
      uint32_t generation = host_link_output_generation();
      if (generation == 0)
        return SPI_STATUS_BUSY;
      portENTER_CRITICAL(&s_state_lock);
      if (s_running) {
        bool same_capture = s_active && s_generation == generation;
        portEXIT_CRITICAL(&s_state_lock);
        return same_capture ? SPI_STATUS_OK : SPI_STATUS_BUSY;
      }
      s_active = true;
      s_running = true;
      s_generation = generation;
      portEXIT_CRITICAL(&s_state_lock);
      if (xTaskCreatePinnedToCore(ss_task,
                                  "screen_share",
                                  SS_TASK_STACK,
                                  (void *)(uintptr_t)generation,
                                  SYS_PRIO_SERVICE_LO,
                                  NULL,
                                  SYS_CORE_UI) != pdPASS) {
        capture_finished();
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_SCREEN_STOP:
      lvgl_screen_share_stop();
      return SPI_STATUS_OK;

    case SPI_ID_SCREEN_KEY:
      if (companion_session_is_exclusive())
        return SPI_STATUS_BUSY;
      if (payload == NULL || plen < 1) {
        return SPI_STATUS_INVALID_ARG;
      }
      inject_key(payload[0]);
      return SPI_STATUS_OK;

    default:
      return SPI_STATUS_UNSUPPORTED;
  }
}

void lvgl_screen_share_stop(void) {
  // Idempotent: the capture task sees s_active=false, frees its buffer and
  // exits on the next tick. Safe to call even when not streaming.
  portENTER_CRITICAL(&s_state_lock);
  s_active = false;
  portEXIT_CRITICAL(&s_state_lock);
}

bool lvgl_screen_share_is_active(void) {
  portENTER_CRITICAL(&s_state_lock);
  bool active = s_active;
  portEXIT_CRITICAL(&s_state_lock);
  return active;
}

bool lvgl_screen_share_is_running(void) {
  portENTER_CRITICAL(&s_state_lock);
  bool is_running = s_running;
  portEXIT_CRITICAL(&s_state_lock);
  return is_running;
}
