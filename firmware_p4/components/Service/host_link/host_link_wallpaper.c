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

#include "host_link_wallpaper.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "led_control.h"
#include "spi_protocol.h"
#include "tos_config.h"
#include "ui_manager.h"
#include "wallpaper_view.h"

#define WALLPAPER_HEADER_SIZE 6U
#define WALLPAPER_STATUS_SIZE 5U
#define WALLPAPER_DIM_MAX     80U
#define WALLPAPER_POLL_MS     100U
#define WALLPAPER_TIMEOUT_US  30000000LL
#define WALLPAPER_ROOT        "/sdcard/wallpapers/"
static const char *TAG = "HOST_WALLPAPER";
static EXT_RAM_BSS_ATTR tos_wallpaper_config_t s_draft;
static atomic_bool s_pending, s_cancelled;
static atomic_int_least32_t s_error;
static uint32_t s_ticket;
static lv_obj_t *s_root;
static lv_timer_t *s_timer;
static wallpaper_view_t *s_view;
static int64_t s_started_at;

static void finish(esp_err_t error) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  wallpaper_view_destroy(s_view);
  s_view = NULL;
  if (s_root != NULL) {
    lv_obj_delete(s_root);
    s_root = NULL;
  }
  if (error == ESP_OK) {
    ESP_LOGI(TAG, "Wallpaper validated and saved");
    led_signal_info();
  } else if (!atomic_load(&s_cancelled)) {
    ESP_LOGW(TAG, "Wallpaper update failed: %s", esp_err_to_name(error));
    led_signal_warning();
  }
  atomic_store(&s_error, error);
  atomic_store(&s_pending, false);
}

static void check_preview(lv_timer_t *timer) {
  (void)timer;
  if (atomic_load(&s_cancelled))
    finish(ESP_ERR_INVALID_STATE);
  else if (wallpaper_view_failed(s_view))
    finish(ESP_FAIL);
  else if (wallpaper_view_ready(s_view))
    finish(tos_config_set_wallpaper(&s_draft));
  else if (esp_timer_get_time() - s_started_at >= WALLPAPER_TIMEOUT_US)
    finish(ESP_ERR_TIMEOUT);
}

static void begin_preview(void *context) {
  (void)context;
  if (atomic_load(&s_cancelled)) {
    finish(ESP_ERR_INVALID_STATE);
    return;
  }
  if (s_draft.kind != TOS_WALLPAPER_FILE) {
    finish(tos_config_set_wallpaper(&s_draft));
    return;
  }
  s_root = lv_obj_create(NULL);
  if (s_root == NULL) {
    ESP_LOGE(TAG, "Cannot allocate wallpaper validation root");
    finish(ESP_ERR_NO_MEM);
    return;
  }
  lv_obj_set_size(
      s_root, lv_display_get_horizontal_resolution(NULL), lv_display_get_vertical_resolution(NULL));
  lv_obj_set_style_pad_all(s_root, 0, 0);
  s_timer = lv_timer_create(check_preview, WALLPAPER_POLL_MS, NULL);
  if (s_timer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate wallpaper validation timer");
    finish(ESP_ERR_NO_MEM);
    return;
  }
  s_started_at = esp_timer_get_time();
  s_view = wallpaper_view_create(s_root, &s_draft);
  check_preview(NULL);
}

void host_wallpaper_stop(void) {
  if (atomic_load(&s_pending))
    atomic_store(&s_cancelled, true);
}

bool host_wallpaper_is_active(void) {
  return atomic_load(&s_pending);
}

uint8_t host_wallpaper_handle(uint16_t command,
                              const uint8_t *payload,
                              uint16_t length,
                              uint8_t *out,
                              uint16_t capacity,
                              uint16_t *out_length) {
  *out_length = 0;
  if (command == SPI_ID_HOST_WALLPAPER_GET) {
    if (length != 0 || capacity < WALLPAPER_HEADER_SIZE + TOS_WALLPAPER_PATH_SIZE)
      return SPI_STATUS_INVALID_ARG;
    if (!ui_acquire())
      return SPI_STATUS_BUSY;
    tos_wallpaper_config_t config = g_config_screen.wallpaper;
    ui_release();
    if (config.kind != TOS_WALLPAPER_FILE)
      config.path[0] = '\0';
    size_t size = strnlen(config.path, sizeof(config.path));
    if (size == sizeof(config.path))
      return SPI_STATUS_ERROR;
    out[0] = config.kind;
    out[1] = config.fit;
    out[2] = config.dim;
    out[3] = config.motion;
    out[4] = size;
    out[5] = size >> 8;
    memcpy(out + WALLPAPER_HEADER_SIZE, config.path, size);
    *out_length = WALLPAPER_HEADER_SIZE + size;
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_WALLPAPER_CANCEL) {
    if (length != 0 || capacity < 1)
      return SPI_STATUS_INVALID_ARG;
    host_wallpaper_stop();
    out[0] = host_wallpaper_is_active();
    *out_length = 1;
    return SPI_STATUS_OK;
  }
  if (command == SPI_ID_HOST_WALLPAPER_STATUS) {
    if (payload == NULL || length != sizeof(s_ticket) || capacity < WALLPAPER_STATUS_SIZE)
      return SPI_STATUS_INVALID_ARG;
    uint32_t ticket;
    memcpy(&ticket, payload, sizeof(ticket));
    if (ticket == 0 || ticket != s_ticket)
      return SPI_STATUS_NOT_FOUND;
    bool pending = atomic_load(&s_pending);
    int32_t error = pending ? ESP_OK : atomic_load(&s_error);
    out[0] = pending;
    memcpy(out + 1, &error, sizeof(error));
    *out_length = WALLPAPER_STATUS_SIZE;
    return SPI_STATUS_OK;
  }
  if (command != SPI_ID_HOST_WALLPAPER_SET)
    return SPI_STATUS_UNSUPPORTED;
  if (payload == NULL || length < WALLPAPER_HEADER_SIZE || capacity < sizeof(s_ticket))
    return SPI_STATUS_INVALID_ARG;
  size_t path_length = payload[4] | ((size_t)payload[5] << 8);
  if (payload[0] > TOS_WALLPAPER_FILE || payload[1] > TOS_WALLPAPER_CONTAIN ||
      payload[2] > WALLPAPER_DIM_MAX || payload[3] > 1 || path_length >= TOS_WALLPAPER_PATH_SIZE ||
      length != WALLPAPER_HEADER_SIZE + path_length ||
      memchr(payload + WALLPAPER_HEADER_SIZE, 0, path_length) != NULL ||
      (payload[0] != TOS_WALLPAPER_FILE && path_length != 0))
    return SPI_STATUS_INVALID_ARG;
  tos_wallpaper_config_t draft = {
      .kind = payload[0], .fit = payload[1], .dim = payload[2], .motion = payload[3]};
  memcpy(draft.path, payload + WALLPAPER_HEADER_SIZE, path_length);
  if (draft.kind == TOS_WALLPAPER_FILE &&
      (strncmp(draft.path, WALLPAPER_ROOT, sizeof(WALLPAPER_ROOT) - 1) != 0 ||
       strchr(draft.path + sizeof(WALLPAPER_ROOT) - 1, '/') != NULL ||
       strchr(draft.path, '\\') != NULL || strstr(draft.path, "..") != NULL ||
       !wallpaper_view_supports(draft.path)))
    return SPI_STATUS_INVALID_ARG;
  if (s_ticket == UINT32_MAX)
    return SPI_STATUS_BUSY;
  bool expected = false;
  if (!atomic_compare_exchange_strong(&s_pending, &expected, true))
    return SPI_STATUS_BUSY;
  s_draft = draft;
  atomic_store(&s_cancelled, false);
  atomic_store(&s_error, ESP_OK);
  if (!ui_acquire()) {
    atomic_store(&s_pending, false);
    return SPI_STATUS_BUSY;
  }
  lv_result_t result = lv_async_call(begin_preview, NULL);
  ui_release();
  if (result != LV_RESULT_OK) {
    atomic_store(&s_pending, false);
    ESP_LOGE(TAG, "Cannot schedule wallpaper validation");
    led_signal_error();
    return SPI_STATUS_ERROR;
  }
  ++s_ticket;
  memcpy(out, &s_ticket, sizeof(s_ticket));
  *out_length = sizeof(s_ticket);
  return SPI_STATUS_OK;
}
