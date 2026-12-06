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

#include "ble_sniffer_ui.h"
#include "bluetooth_service.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "lvgl.h"

#include "ble_sniffer.h"
#include "ui_chrome.h"
#include "notify_ui.h"
#include "control_skin_ui.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_theme.h"

static const char *TAG = "BLE_SNIFFER_UI";

#define FEED_TICK_MS 200

#define MAX_ROWS     7
#define ROW_LEN      40
#define FEED_BUF_LEN (MAX_ROWS * ROW_LEN)

#define SNIFF_ICON "/assets/icons/monitoring.bin"

#define STATUS_Y      48
#define FRAMES_CARD_W 150
#define FRAMES_CARD_H 34
#define FRAMES_CARD_Y 70
#define HEX_PANEL_W   224
#define HEX_PANEL_H   LV_MIN(150, ui_screen_h() - HEX_PANEL_Y - UI_CHROME_FOOTER_H)
#define HEX_PANEL_Y   112
#define HEX_PANEL_PAD 8

static lv_obj_t *s_screen = NULL;
static lv_timer_t *s_feed_timer = NULL;
static lv_obj_t *s_count_label = NULL;
static lv_obj_t *s_hex_label = NULL;
static lv_obj_t *s_hex_panel = NULL;
static bool s_has_session = false;

static char s_rows[MAX_ROWS][ROW_LEN];
static int s_row_count = 0;
static uint32_t s_frames = 0;
static uint32_t s_rendered_frames = 0;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void ble_sniffer_input(const input_event_t *ev, void *ctx);
static void feed_tick_cb(lv_timer_t *timer);

void ui_ble_sniffer_stop(void) {
  if (s_feed_timer != NULL) {
    lv_timer_delete(s_feed_timer);
    s_feed_timer = NULL;
  }
  if (s_has_session) {
    s_has_session = false;
    ble_sniffer_set_observer(NULL);
    ble_sniffer_stop();
    if (bluetooth_service_deinit() != ESP_OK)
      ESP_LOGW(TAG, "BLE shutdown failed");
  }
}

static void sniffer_observer(const ble_sniffer_adv_t *adv) {
  const uint8_t *addr = adv->addr;
  char row[ROW_LEN];
  int n = snprintf(row,
                   sizeof(row),
                   "%02X:%02X:%02X:%02X:%02X:%02X %d",
                   addr[5],
                   addr[4],
                   addr[3],
                   addr[2],
                   addr[1],
                   addr[0],
                   adv->rssi);
  for (int i = 0; i < adv->len && n > 0 && n < (int)sizeof(row) - 3; i++)
    n += snprintf(row + n, sizeof(row) - n, " %02X", adv->data[i]);

  portENTER_CRITICAL(&s_lock);
  if (s_row_count < MAX_ROWS) {
    memcpy(s_rows[s_row_count], row, sizeof(row));
    s_row_count++;
  } else {
    for (int i = 1; i < MAX_ROWS; i++)
      memcpy(s_rows[i - 1], s_rows[i], ROW_LEN);
    memcpy(s_rows[MAX_ROWS - 1], row, sizeof(row));
  }
  s_frames++;
  portEXIT_CRITICAL(&s_lock);
}

static void render_rows(void) {
  if (s_hex_label == NULL)
    return;
  char rows[MAX_ROWS][ROW_LEN];
  int count;
  portENTER_CRITICAL(&s_lock);
  count = s_row_count;
  memcpy(rows, s_rows, sizeof(rows));
  portEXIT_CRITICAL(&s_lock);

  char buf[FEED_BUF_LEN];
  size_t pos = 0;
  for (int i = 0; i < count && pos < sizeof(buf); i++) {
    int m = snprintf(buf + pos, sizeof(buf) - pos, (i == 0) ? "%s" : "\n%s", rows[i]);
    if (m < 0)
      break;
    pos += (size_t)m;
  }
  if (count == 0)
    snprintf(buf, sizeof(buf), "Waiting for frames...");
  lv_label_set_text(s_hex_label, buf);
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_ble_sniffer_stop();
  s_screen = s_count_label = s_hex_label = s_hex_panel = NULL;
}

void ui_ble_sniffer_open(void) {
  ui_ble_sniffer_stop();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_feed_timer = NULL;
  s_count_label = NULL;
  s_hex_label = NULL;
  s_hex_panel = NULL;
  portENTER_CRITICAL(&s_lock);
  s_row_count = 0;
  s_frames = 0;
  portEXIT_CRITICAL(&s_lock);
  s_rendered_frames = 0;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  if (ui_chrome_header(s_screen, "SNIFFER", SNIFF_ICON) == NULL ||
      ui_chrome_footer(s_screen, "UP/DOWN Scroll  BACK Stop") == NULL)
    goto cleanup;

  lv_obj_t *status = lv_label_create(s_screen);
  if (status == NULL)
    goto cleanup;
  lv_label_set_text(status, "Sniffing...");
  lv_obj_set_style_text_color(status, current_theme.text_main, 0);
  lv_obj_set_style_text_font(status, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(status, LV_ALIGN_TOP_MID, 0, STATUS_Y);

  lv_obj_t *card = control_skin_card_create(s_screen, FRAMES_CARD_W, FRAMES_CARD_H);
  if (card == NULL)
    goto cleanup;
  lv_obj_align(card, LV_ALIGN_TOP_MID, 0, FRAMES_CARD_Y);

  s_count_label = lv_label_create(card);
  if (s_count_label == NULL)
    goto cleanup;
  lv_label_set_text(s_count_label, "Frames: 0");
  lv_obj_set_style_text_color(s_count_label, current_theme.border_accent, 0);
  lv_obj_set_style_text_font(s_count_label, &lv_font_montserrat_16, 0);
  lv_obj_center(s_count_label);

  lv_obj_t *panel = control_skin_card_create(s_screen, HEX_PANEL_W, HEX_PANEL_H);
  if (panel == NULL)
    goto cleanup;
  s_hex_panel = panel;
  ui_scroll_vertical(panel);
  lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, HEX_PANEL_Y);
  lv_obj_set_style_pad_all(panel, HEX_PANEL_PAD, 0);

  s_hex_label = lv_label_create(panel);
  if (s_hex_label == NULL)
    goto cleanup;
  lv_obj_set_width(s_hex_label, LV_PCT(100));
  lv_label_set_long_mode(s_hex_label, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(s_hex_label, LV_SIZE_CONTENT);
  lv_label_set_text(s_hex_label, "");
  lv_obj_set_style_text_color(s_hex_label, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_hex_label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(s_hex_label, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_align(s_hex_label, LV_ALIGN_TOP_LEFT, 0, 0);

  ui_input_set_screen_handler(ble_sniffer_input, NULL);

  s_feed_timer = lv_timer_create(feed_tick_cb, FEED_TICK_MS, NULL);
  if (s_feed_timer == NULL)
    goto cleanup;
  s_has_session = true;
  ble_sniffer_set_observer(sniffer_observer);
  esp_err_t err = ble_sniffer_start();
  if (err != ESP_OK) {
    ui_ble_sniffer_stop();
    lv_label_set_text(status, "Radio unavailable");
    lv_label_set_text(s_hex_label, "Could not start sniffer (C5?)");
    ESP_LOGE(TAG, "ble_sniffer_start failed: %s", esp_err_to_name(err));
  }

  ui_feedback(UI_FB_SELECT);
  ui_screen_load_owned(&s_screen, s_screen);
  ESP_LOGD(TAG, "BLE sniffer screen opened");
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate Bluetooth sniffer screen");
  ui_ble_sniffer_stop();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = s_count_label = s_hex_label = s_hex_panel = NULL;
  notify(NOTIFY_WARNING, "Bluetooth screen unavailable");
  ui_switch_screen(SCREEN_BLE_MENU);
}

static void feed_tick_cb(lv_timer_t *timer) {
  if (lv_screen_active() != s_screen) {
    ui_ble_sniffer_stop();
    return;
  }

  uint32_t frames;
  portENTER_CRITICAL(&s_lock);
  frames = s_frames;
  portEXIT_CRITICAL(&s_lock);

  if (frames == s_rendered_frames)
    return;
  s_rendered_frames = frames;

  render_rows();
  if (s_count_label != NULL)
    lv_label_set_text_fmt(s_count_label, "Frames: %lu", (unsigned long)frames);
}

static void ble_sniffer_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  if (s_hex_panel != NULL && (press || ev->action == INPUT_ACTION_REPEAT) &&
      (ev->button == INPUT_BTN_UP || ev->button == INPUT_BTN_DOWN)) {
    ui_scroll_move(s_hex_panel, ev->button == INPUT_BTN_UP ? -UI_SCROLL_STEP : UI_SCROLL_STEP);
    return;
  }
  switch (ev->button) {
    case INPUT_BTN_BACK:
      if (press) {
        ui_switch_screen(SCREEN_BLE_DETECT_MENU);
      }
      break;
    default:
      break;
  }
}
