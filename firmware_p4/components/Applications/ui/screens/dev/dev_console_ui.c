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

#include "dev_console_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "lvgl.h"
#include "esp_log.h"
#include "st7789.h"

#include "assets_manager.h"
#include "battery_service.h"
#include "bluetooth_service.h"
#include "spi_bridge.h"
#include "terminal_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "notify_ui.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"
#include "wifi_service.h"

static const char *TAG = "DEV_CONSOLE_UI";

#define STREAM_TIMER_MS 350

#define TITLE       "CONSOLE"
#define ICON        "/assets/icons/monitoring.bin"
#define FOOTER_HINT "UP/DOWN scroll   BACK exit"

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
#define SEED_LINES   6

#define STATUS_KINDS    6
#define STATUS_LINE_LEN 64

static void format_status_line(int idx, char *buf, size_t n) {
  switch (idx % STATUS_KINDS) {
    case 0:
      snprintf(buf,
               n,
               "[heap] int %uKB dma %uKB",
               (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
               (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DMA) / 1024));
      break;
    case 1:
      snprintf(buf,
               n,
               "[psram] free %uKB",
               (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
      break;
    case 2:
      snprintf(buf, n, "[c5] bridge %s", spi_bridge_is_alive() ? "alive" : "down");
      break;
    case 3: {
      battery_snapshot_t b;
      if (battery_service_get(&b) && b.valid) {
        snprintf(buf,
                 n,
                 "[batt] %umV %s",
                 (unsigned)b.vbat_mv,
                 b.charging ? "chg" : (b.vbus_present ? "usb" : "bat"));
      } else {
        snprintf(buf, n, "[batt] --");
      }
      break;
    }
    case 4:
      snprintf(buf,
               n,
               "[radio] wifi %s ble %s",
               wifi_service_is_active() ? "on" : "off",
               bluetooth_service_is_running_cached() ? "on" : "off");
      break;
    default:
      snprintf(buf,
               n,
               "[sys] up %lus scr %d",
               (unsigned long)(lv_tick_get() / 1000),
               (int)ui_current_screen());
      break;
  }
}

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_term = NULL;
static lv_timer_t *s_stream = NULL;

static int s_line_idx = 0;
static bool s_follow = true;

static char s_trim_buf[LOG_KEEP + 1];

static void push_line(void) {
  if (s_term == NULL)
    return;

  char line[STATUS_LINE_LEN];
  format_status_line(s_line_idx, line, sizeof(line));
  lv_textarea_add_text(s_term, line);
  lv_textarea_add_text(s_term, "\n");

  s_line_idx++;
  if (s_line_idx >= STATUS_KINDS)
    s_line_idx = 0;

  const char *txt = lv_textarea_get_text(s_term);
  size_t len = (txt != NULL) ? strlen(txt) : 0;
  if (len > LOG_SOFT_CAP) {
    const char *tail = txt + (len - LOG_KEEP);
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

  lv_obj_update_layout(s_term);
  int32_t bottom = lv_obj_get_scroll_y(s_term) + lv_obj_get_scroll_bottom(s_term);
  lv_obj_scroll_to_y(s_term, bottom, LV_ANIM_OFF);
}

static void stream_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(t);
    s_stream = NULL;
    return;
  }
  if (ui_input_is_locked())
    return;
  if (!s_follow)
    return;
  push_line();
}

static void dev_console_input(const input_event_t *ev, void *ctx) {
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
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_DEV_MENU);
      break;
    default:
      break;
  }
}

static void on_delete(lv_event_t *e) {
  if (lv_event_get_target(e) == s_screen)
    ui_dev_console_close();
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

  for (int i = 0; i < SEED_LINES; i++)
    push_line();

  s_stream = lv_timer_create(stream_cb, STREAM_TIMER_MS, NULL);
  if (s_stream == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, on_delete, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(dev_console_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return true;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate console screen");
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = s_term = NULL;
  return false;
}

void ui_dev_console_close(void) {
  if (s_stream != NULL) {
    lv_timer_delete(s_stream);
    s_stream = NULL;
  }
}

void ui_dev_console_open(void) {
  ui_dev_console_close();
  s_screen = NULL;
  s_term = NULL;
  s_stream = NULL;
  s_line_idx = 0;
  s_follow = true;
  s_trim_buf[0] = '\0';

  if (!build_screen()) {
    notify(NOTIFY_WARNING, "Console unavailable");
    ui_switch_screen(SCREEN_DEV_MENU);
  }
}
