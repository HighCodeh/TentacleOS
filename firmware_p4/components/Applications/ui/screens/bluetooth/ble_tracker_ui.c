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

#include "ble_tracker_ui.h"
#include "bluetooth_service.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

#include "tracker_detector.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_scroll.h"
#include "ui_semantic.h"
#include "control_skin_ui.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "waves_ui.h"

static const char *TAG = "BLE_TRACKER_UI";

#define POLL_MS 800

#define MAC_LEN        18
#define DETAIL_LEN     48
#define TRACKERS_SHOWN 3

#define COL_ALERT UI_COL_DANGER

#define TRACK_ICON "/assets/icons/troubleshoot.bin"

#define BANNER_H     46
#define CARD_PAD     8
#define STATUS_Y_OFS 64
#define SUB_Y_OFS    88

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_body;
static lv_timer_t *s_poll_timer = NULL;
static bool s_is_showing_results = false;

static lv_obj_t *s_banner = NULL;

static void ble_tracker_input(const input_event_t *ev, void *ctx);
static void poll_cb(lv_timer_t *timer);
static void build_scanning_view(void);
static void build_results_view(void);

void ui_ble_tracker_stop(void) {
  s_body = NULL;
  if (s_poll_timer != NULL) {
    lv_timer_delete(s_poll_timer);
    s_poll_timer = NULL;
  }
  tracker_detector_stop();
  if (bluetooth_service_deinit() != ESP_OK)
    ESP_LOGW(TAG, "BLE shutdown failed");
}

static void clear_screen_children(void) {
  s_body = NULL;
  lv_obj_clean(s_screen);
  s_banner = NULL;
}

static bool make_tracker_card(lv_obj_t *parent, const char *name, const char *mac, int8_t rssi) {
  char detail[DETAIL_LEN];
  snprintf(detail, sizeof(detail), "%s   %d dBm", mac, rssi);
  ui_list_row_t row = ui_list_row_create(
      parent, &(ui_list_entry_t){.title = name, .detail = detail, .icon = FILE_ICON_FILE});
  return row.root != NULL;
}

static void build_scanning_view(void) {
  clear_screen_children();

  ui_chrome_header(s_screen, "TRACKER SCAN", TRACK_ICON);
  ui_chrome_footer(s_screen, "BACK Cancel");

  waves_create(s_screen, LV_ALIGN_CENTER, 0, -20, NULL, TRACK_ICON);

  lv_obj_t *status = lv_label_create(s_screen);
  lv_label_set_text(status, "Scanning for trackers");
  lv_obj_set_style_text_color(status, current_theme.text_main, 0);
  lv_obj_set_style_text_font(status, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(status, LV_ALIGN_CENTER, 0, STATUS_Y_OFS);

  lv_obj_t *sub = lv_label_create(s_screen);
  lv_label_set_text(sub, "Hold still while we listen");
  lv_obj_set_style_text_color(sub, current_theme.text_secondary, 0);
  lv_obj_set_style_text_font(sub, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(sub, LV_ALIGN_CENTER, 0, SUB_Y_OFS);
}

static void build_results_view(void) {
  clear_screen_children();

  ui_chrome_header(s_screen, "TRACKERS", TRACK_ICON);
  ui_chrome_footer(s_screen, "UP/DOWN scroll  BACK exit");

  lv_obj_t *body = ui_list_create(s_screen);
  s_body = body;
  if (body == NULL)
    return;

  s_banner = control_skin_card_create(body, lv_pct(100), BANNER_H);
  if (s_banner == NULL)
    return;
  lv_obj_set_style_pad_all(s_banner, CARD_PAD, 0);
  lv_obj_set_style_bg_color(s_banner, lv_color_hex(COL_ALERT), 0);
  lv_obj_set_style_bg_opa(s_banner, LV_OPA_20, 0);
  lv_obj_set_style_border_color(s_banner, lv_color_hex(COL_ALERT), 0);
  lv_obj_set_style_shadow_color(s_banner, lv_color_hex(COL_ALERT), 0);
  lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *alert = lv_label_create(s_banner);
  if (alert == NULL)
    return;
  lv_obj_set_width(alert, lv_pct(100));
  lv_label_set_long_mode(alert, LV_LABEL_LONG_DOT);
  lv_label_set_text(alert, LV_SYMBOL_WARNING "  TRACKER NEARBY");
  lv_obj_set_style_text_color(alert, lv_color_hex(COL_ALERT), 0);
  lv_obj_set_style_text_font(alert, &lv_font_montserrat_14, 0);
  lv_obj_align(alert, LV_ALIGN_LEFT_MID, 0, -8);

  lv_obj_t *alert_sub = lv_label_create(s_banner);
  if (alert_sub == NULL)
    return;
  lv_obj_set_width(alert_sub, lv_pct(100));
  lv_label_set_long_mode(alert_sub, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_color(alert_sub, current_theme.text_main, 0);
  lv_obj_set_style_text_font(alert_sub, &lv_font_montserrat_12, 0);
  lv_obj_align(alert_sub, LV_ALIGN_LEFT_MID, 0, 12);

  uint16_t count = 0;
  tracker_detector_record_t *rec = tracker_detector_get_results(&count);
  int shown = 0;
  for (uint16_t i = 0; i < count && shown < TRACKERS_SHOWN && rec != NULL; i++) {
    char mac[MAC_LEN];
    const char *type = (rec[i].type_str[0] != '\0') ? rec[i].type_str : "Tracker";
    snprintf(mac,
             sizeof(mac),
             "%02X:%02X:%02X:%02X:%02X:%02X",
             rec[i].addr[5],
             rec[i].addr[4],
             rec[i].addr[3],
             rec[i].addr[2],
             rec[i].addr[1],
             rec[i].addr[0]);
    if (!make_tracker_card(body, type, mac, rec[i].rssi))
      break;
    if (shown == 0)
      lv_label_set_text_fmt(alert_sub, "%s in range", type);
    shown++;
  }

  if (shown > 0) {
    lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_fade_in(s_banner, UI_CONTENT_FADE_MS, 0);
  }

  lv_obj_fade_in(body, UI_CONTENT_FADE_MS, 0);
}

void ui_ble_tracker_open(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_poll_timer = NULL;
  s_banner = NULL;
  s_is_showing_results = false;

  s_screen = ui_chrome_screen_create();

  build_scanning_view();

  ui_input_set_screen_handler(ble_tracker_input, NULL);

  if (!tracker_detector_start()) {
    notify(NOTIFY_WARNING, "Radio unavailable");
    ESP_LOGE(TAG, "tracker_detector_start failed");
  } else {
    s_poll_timer = lv_timer_create(poll_cb, POLL_MS, NULL);
  }

  ui_screen_load_owned(&s_screen, s_screen);
  ESP_LOGD(TAG, "BLE tracker screen opened");
}

static void poll_cb(lv_timer_t *timer) {
  if (lv_screen_active() != s_screen) {
    ui_ble_tracker_stop();
    return;
  }

  uint16_t count = 0;
  (void)tracker_detector_get_results(&count);
  if (count == 0)
    return;

  static uint16_t s_last_shown = 0;
  if (!s_is_showing_results || count != s_last_shown) {
    bool first = !s_is_showing_results;
    s_is_showing_results = true;
    s_last_shown = count;
    build_results_view();
    if (first)
      ui_feedback(UI_FB_READ);
  }
}

static void ble_tracker_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  if (s_body != NULL && (press || ev->action == INPUT_ACTION_REPEAT) &&
      (ev->button == INPUT_BTN_UP || ev->button == INPUT_BTN_DOWN)) {
    ui_scroll_move(s_body, ev->button == INPUT_BTN_UP ? -UI_SCROLL_STEP : UI_SCROLL_STEP);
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
