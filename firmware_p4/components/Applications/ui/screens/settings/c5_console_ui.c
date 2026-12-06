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

#include "c5_console_ui.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

#include "lvgl.h"
#include "esp_log.h"
#include "st7789.h"

#include "assets_manager.h"
#include "c5_flasher.h"
#include "notify_ui.h"
#include "spi_bridge.h"
#include "spi_protocol.h"
#include "sys_prio.h"
#include "terminal_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"

static const char *TAG = "C5_CONSOLE_UI";

#define DRAIN_TICK_MS 120

#define TITLE       "C5 CONSOLE"
#define ICON        "/assets/icons/monitoring.bin"
#define FOOTER_HINT "LEFT clear  OK follow  RIGHT sync"

#define BODY_X          6
#define BODY_TOP_PAD    4
#define BODY_BOTTOM_PAD 4
#define RIGHT_GUTTER    16
#define BODY_Y          (UI_CHROME_HEADER_H + BODY_TOP_PAD)
#define TERM_W          (ui_screen_w() - BODY_X - RIGHT_GUTTER)
#define TERM_H          (ui_screen_h() - BODY_Y - UI_CHROME_FOOTER_H - BODY_BOTTOM_PAD)

#define LINE_STEP   24
#define FOLLOW_SLOP 2

#define LOG_SOFT_CAP 1400
#define LOG_KEEP     1000

#define RING_SIZE   4096
#define DRAIN_CHUNK 512

#define SYNC_TASK_STACK 3072

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_term = NULL;
static lv_timer_t *s_drain = NULL;
static bool s_follow = true;
static bool s_sync_busy = false;
EXT_RAM_BSS_ATTR static char s_trim_buf[LOG_KEEP + 1];

EXT_RAM_BSS_ATTR static char s_hist[RING_SIZE];
static volatile uint32_t s_hist_head = 0;
static volatile uint64_t s_hist_total = 0;
static portMUX_TYPE s_hist_mux = portMUX_INITIALIZER_UNLOCKED;
static uint64_t s_read_cursor = 0;

static void hist_write(const char *data, uint16_t len);

static void hist_clear(void) {
  portENTER_CRITICAL(&s_hist_mux);
  s_hist_head = 0;
  s_hist_total = 0;
  portEXIT_CRITICAL(&s_hist_mux);
  s_read_cursor = 0;
}

static void hist_write_line(const char *text) {
  if (text == NULL)
    return;
  hist_write(text, (uint16_t)strlen(text));
  hist_write("\n", 1);
}

static void hist_write(const char *data, uint16_t len) {
  portENTER_CRITICAL(&s_hist_mux);
  for (uint16_t i = 0; i < len; i++) {
    s_hist[s_hist_head] = data[i];
    s_hist_head = (s_hist_head + 1) % RING_SIZE;
    s_hist_total++;
  }
  portEXIT_CRITICAL(&s_hist_mux);
}

static uint16_t hist_read_since(char *out, uint16_t cap, uint64_t *cursor) {
  portENTER_CRITICAL(&s_hist_mux);
  uint64_t total = s_hist_total;
  if (*cursor > total)
    *cursor = total;
  uint64_t behind = total - *cursor;
  if (behind > RING_SIZE) {
    *cursor = total - RING_SIZE;
    behind = RING_SIZE;
  }
  uint32_t want = (behind > cap) ? cap : (uint32_t)behind;
  uint32_t start = (uint32_t)((s_hist_head + RING_SIZE - (uint32_t)behind) % RING_SIZE);
  uint16_t n = 0;
  for (uint32_t i = 0; i < want; i++)
    out[n++] = s_hist[(start + i) % RING_SIZE];
  *cursor += n;
  portEXIT_CRITICAL(&s_hist_mux);
  return n;
}

static void on_c5_log(spi_id_t id, const uint8_t *payload, uint8_t len) {
  (void)id;
  if (payload == NULL || len < 2)
    return;
  hist_write((const char *)(payload + 1), (uint16_t)(len - 1));
  if (payload[len - 1] != '\n')
    hist_write("\n", 1);
}

static void append_text(const char *txt) {
  if (s_term == NULL || txt == NULL || txt[0] == '\0')
    return;
  lv_textarea_add_text(s_term, txt);

  const char *cur = lv_textarea_get_text(s_term);
  size_t len = (cur != NULL) ? strlen(cur) : 0;
  if (len > LOG_SOFT_CAP) {
    const char *tail = cur + (len - LOG_KEEP);
    const char *nl = strchr(tail, '\n');
    if (nl != NULL)
      tail = nl + 1;
    size_t keep = strlen(tail);
    if (keep > LOG_KEEP)
      keep = LOG_KEEP;
    memcpy(s_trim_buf, tail, keep);
    s_trim_buf[keep] = '\0';
    lv_textarea_set_text(s_term, s_trim_buf);
  }

  if (s_follow) {
    lv_obj_update_layout(s_term);
    int32_t bottom = lv_obj_get_scroll_y(s_term) + lv_obj_get_scroll_bottom(s_term);
    lv_obj_scroll_to_y(s_term, bottom, LV_ANIM_OFF);
  }
}

static void drain_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(t);
    s_drain = NULL;
    return;
  }
  char chunk[DRAIN_CHUNK + 1];
  uint16_t n = hist_read_since(chunk, DRAIN_CHUNK, &s_read_cursor);
  if (n == 0)
    return;
  chunk[n] = '\0';
  append_text(chunk);
}

static void sync_done(void *data) {
  esp_err_t result = (esp_err_t)(intptr_t)data;
  s_sync_busy = false;
  char line[64];
  snprintf(
      line, sizeof(line), "[P4] C5 link: %s", result == ESP_OK ? "ALIVE" : esp_err_to_name(result));
  hist_write_line(line);
  notify(result == ESP_OK ? NOTIFY_SAVED : NOTIFY_WARNING,
         result == ESP_OK ? "C5 link restored" : "C5 did not answer");
}

static void sync_task(void *arg) {
  (void)arg;
  esp_err_t result = c5_flasher_sync();
  ui_async_call(sync_done, (void *)(intptr_t)result);
  vTaskDelete(NULL);
}

static void start_sync(void) {
  if (s_sync_busy)
    return;
  s_sync_busy = true;
  hist_write_line("[P4] Synchronizing C5 link...");
  if (xTaskCreatePinnedToCore(sync_task,
                              "c5_ui_sync",
                              SYNC_TASK_STACK,
                              NULL,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    s_sync_busy = false;
    hist_write_line("[P4] Could not start sync task");
    notify(NOTIFY_WARNING, "C5 sync busy");
  }
}

static void c5_console_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);
  switch (ev->button) {
    case INPUT_BTN_UP:
      if (nav) {
        ui_scroll_move(s_term, -LINE_STEP);
        s_follow = false;
      }
      break;
    case INPUT_BTN_DOWN:
      if (nav) {
        int32_t scroll_bottom = lv_obj_get_scroll_bottom(s_term);
        ui_scroll_move(s_term, LINE_STEP);
        if (scroll_bottom <= LINE_STEP + FOLLOW_SLOP)
          s_follow = true;
      }
      break;
    case INPUT_BTN_LEFT:
      if (press) {
        hist_clear();
        if (s_term != NULL)
          lv_textarea_set_text(s_term, "");
        s_follow = true;
        hist_write_line("[P4] C5 console cleared");
      }
      break;
    case INPUT_BTN_RIGHT:
      if (press)
        start_sync();
      break;
    case INPUT_BTN_OK:
      if (press) {
        s_follow = !s_follow;
        if (s_follow && s_term != NULL) {
          lv_obj_update_layout(s_term);
          int32_t bottom = lv_obj_get_scroll_y(s_term) + lv_obj_get_scroll_bottom(s_term);
          lv_obj_scroll_to_y(s_term, bottom, LV_ANIM_OFF);
        }
        notify(NOTIFY_INFO, s_follow ? "Console follow ON" : "Console follow paused");
      }
      break;
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_C5_STATUS);
      break;
    default:
      break;
  }
}

static void on_delete(lv_event_t *e) {
  if (lv_event_get_target(e) == s_screen)
    ui_c5_console_close();
}

static bool build_screen(void) {
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;

  if (ui_chrome_header(s_screen, TITLE, ICON) == NULL ||
      ui_chrome_footer(s_screen, FOOTER_HINT) == NULL)
    goto cleanup;

  s_term = terminal_ui_create(s_screen, TERM_W, TERM_H, LV_ALIGN_TOP_LEFT, BODY_X, BODY_Y);
  if (s_term == NULL)
    goto cleanup;

  lv_textarea_set_placeholder_text(s_term, "Waiting for C5 log...");

  s_drain = lv_timer_create(drain_cb, DRAIN_TICK_MS, NULL);
  if (s_drain == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, on_delete, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(c5_console_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return true;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate console screen");
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = s_term = NULL;
  return false;
}

void ui_c5_console_close(void) {
  if (s_drain != NULL) {
    lv_timer_delete(s_drain);
    s_drain = NULL;
  }
}

void ui_c5_console_open(void) {
  ui_c5_console_close();
  s_screen = NULL;
  s_term = NULL;
  s_drain = NULL;
  s_follow = true;
  s_trim_buf[0] = '\0';
  s_read_cursor = 0;

  spi_bridge_register_stream_cb(SPI_ID_SYSTEM_LOG, on_c5_log);
  hist_write_line(spi_bridge_is_alive() ? "[P4] C5 link ALIVE"
                                        : "[P4] C5 link DOWN - RIGHT to sync");
  if (!build_screen()) {
    notify(NOTIFY_WARNING, "Console unavailable");
    ui_switch_screen(SCREEN_C5_STATUS);
  }
}
