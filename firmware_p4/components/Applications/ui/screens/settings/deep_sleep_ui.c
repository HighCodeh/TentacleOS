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

#include "deep_sleep_ui.h"

#include "esp_log.h"

#include "led_control.h"
#include "power_sleep.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

#define SLEEP_REFRESH_MS 250U
#define SLEEP_PAD        12
#define SLEEP_GAP        10

static const char *TAG = "DEEP_SLEEP_UI";
static lv_obj_t *s_screen, *s_body, *s_state, *s_reason, *s_hint;
static lv_timer_t *s_timer;

static void refresh(lv_timer_t *timer) {
  (void)timer;
  power_sleep_status_t status = power_sleep_get_status();
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_color(s_body, current_theme.bg_secondary, 0);
  lv_obj_set_style_border_color(s_body, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_state, current_theme.text_main, 0);
  lv_obj_set_style_text_color(s_reason, current_theme.text_main, 0);
  lv_obj_set_style_text_color(s_hint, current_theme.text_secondary, 0);
  if (status.is_pending)
    lv_label_set_text_fmt(s_state, "Waiting: %lu s", (unsigned long)status.remaining_seconds);
  else
    lv_label_set_text(s_state, status.error == ESP_OK ? "Deep sleep" : "Could not sleep");
  if (status.error == ESP_OK)
    lv_label_set_text(s_reason, status.reason);
  else
    lv_label_set_text_fmt(s_reason, "%s\n%s", status.reason, esp_err_to_name(status.error));
}

void ui_deep_sleep_close(void) {
  if (s_timer) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (power_sleep_get_status().is_pending)
    power_sleep_request_deep(false);
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_deep_sleep_close();
}

static void handle_input(const input_event_t *event, void *context) {
  (void)context;
  if (event->action != INPUT_ACTION_PRESS)
    return;
  if (event->button == INPUT_BTN_BACK) {
    ui_switch_screen(SCREEN_SETTINGS);
  } else if (event->button == INPUT_BTN_OK && s_timer && !power_sleep_get_status().is_pending) {
    power_sleep_request_deep(true);
    ESP_LOGI(TAG, "Manual deep sleep requested");
    led_signal_info();
    refresh(NULL);
  }
}

static lv_obj_t *make_label(lv_obj_t *parent) {
  lv_obj_t *label = lv_label_create(parent);
  if (!label)
    return NULL;
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
  return label;
}

void ui_deep_sleep_open(void) {
  if (s_screen)
    lv_obj_delete(s_screen);
  s_screen = lv_obj_create(NULL);
  if (!s_screen)
    goto cleanup;
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
  ui_chrome_header(s_screen, "DEEP SLEEP", "/assets/icons/power_settings_new.bin");
  ui_chrome_footer(s_screen, "OK Retry   BACK Cancel");
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(handle_input, NULL);
  s_body = lv_obj_create(s_screen);
  if (!s_body)
    goto cleanup;
  lv_obj_set_pos(s_body, SLEEP_PAD, UI_CHROME_HEADER_H + SLEEP_GAP);
  lv_obj_set_size(s_body,
                  ui_screen_w() - SLEEP_PAD * 2,
                  ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - SLEEP_GAP * 2);
  lv_obj_set_style_pad_all(s_body, SLEEP_PAD, 0);
  lv_obj_set_style_pad_row(s_body, SLEEP_GAP, 0);
  lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
  s_state = make_label(s_body);
  s_reason = make_label(s_body);
  s_hint = make_label(s_body);
  if (!s_state || !s_reason || !s_hint)
    goto cleanup;
  lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_12, 0);
  lv_label_set_text(s_hint, "Unplug USB. Stop radios/apps.\nBACK wakes after sleep.");
  s_timer = lv_timer_create(refresh, SLEEP_REFRESH_MS, NULL);
  if (!s_timer)
    goto cleanup;
  ui_screen_load_owned(&s_screen, s_screen);
  power_sleep_request_deep(true);
  ESP_LOGI(TAG, "Manual deep sleep requested");
  led_signal_info();
  refresh(NULL);
  return;
cleanup:
  ui_deep_sleep_close();
  if (s_screen) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  ESP_LOGE(TAG, "Cannot allocate deep sleep screen");
  led_signal_error();
  ui_switch_screen(SCREEN_SETTINGS);
}
