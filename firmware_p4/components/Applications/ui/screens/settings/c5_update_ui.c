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

#include "c5_update_ui.h"

#include "esp_log.h"
#include "lvgl.h"

#include "c5_update.h"
#include "control_skin_ui.h"
#include "led_control.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_theme.h"

#define MARGIN        12
#define GAP           8
#define ACTION_HEIGHT 36
#define BAR_HEIGHT    12
#define POLL_MS       200
#define SCROLL_STEP   40
#define PERCENT_MAX   100

static const char *TAG = "C5_UPDATE_UI";
static lv_obj_t *s_screen, *s_body, *s_title, *s_detail, *s_bar, *s_progress;
static lv_obj_t *s_action, *s_action_text;
static lv_timer_t *s_timer;
static bool s_confirm;

static void refresh(lv_timer_t *timer);
static void return_after_failure(void *context);
static void input(const input_event_t *event, void *context);
static void clicked(lv_event_t *event);
static void deleted(lv_event_t *event);
static lv_obj_t *make_label(lv_obj_t *parent, lv_color_t color);

void ui_c5_update_close(void) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  s_confirm = false;
}

esp_err_t ui_c5_update_start_confirmed(void) {
  if (ui_current_screen() != SCREEN_C5_UPDATE || s_screen == NULL || s_timer == NULL)
    return ESP_ERR_INVALID_STATE;
  uint32_t generation = 0;
  esp_err_t error = c5_update_start(&generation);
  s_confirm = false;
  refresh(NULL);
  return error;
}

void ui_c5_update_open(void) {
  ui_c5_update_close();
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  if (lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL) == NULL ||
      ui_chrome_header(s_screen, "UPDATE C5", "/assets/icons/system_update.bin") == NULL ||
      ui_chrome_footer(s_screen, "UP/DOWN details   BACK return") == NULL)
    goto cleanup;
  s_body = control_skin_card_create(s_screen,
                                    ui_screen_w() - MARGIN * 2,
                                    ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H -
                                        GAP * 3 - ACTION_HEIGHT);
  if (s_body == NULL)
    goto cleanup;
  lv_obj_set_pos(s_body, MARGIN, UI_CHROME_HEADER_H + GAP);
  ui_scroll_vertical(s_body);
  lv_obj_set_style_bg_color(s_body, current_theme.bg_secondary, 0);
  lv_obj_set_style_border_color(s_body, current_theme.border_accent, 0);
  lv_obj_set_style_pad_all(s_body, GAP, 0);
  lv_obj_set_style_pad_row(s_body, GAP, 0);
  lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
  s_title = make_label(s_body, current_theme.border_accent);
  s_detail = make_label(s_body, current_theme.text_main);
  s_bar = control_skin_progress_create(s_body);
  s_progress = make_label(s_body, current_theme.text_secondary);
  if (s_title == NULL || s_detail == NULL || s_bar == NULL || s_progress == NULL)
    goto cleanup;
  lv_obj_set_size(s_bar, lv_pct(PERCENT_MAX), BAR_HEIGHT);
  lv_bar_set_range(s_bar, 0, PERCENT_MAX);
  s_action = control_skin_card_create(s_screen, ui_screen_w() - MARGIN * 2, ACTION_HEIGHT);
  if (s_action == NULL)
    goto cleanup;
  lv_obj_set_pos(s_action, MARGIN, ui_screen_h() - UI_CHROME_FOOTER_H - GAP - ACTION_HEIGHT);
  lv_obj_set_style_bg_color(s_action, current_theme.bg_secondary, 0);
  lv_obj_set_style_border_color(s_action, current_theme.border_accent, 0);
  lv_obj_set_style_pad_all(s_action, 0, 0);
  lv_obj_remove_flag(s_action, LV_OBJ_FLAG_SCROLLABLE);
  s_action_text = make_label(s_action, current_theme.text_main);
  if (s_action_text == NULL)
    goto cleanup;
  lv_obj_set_style_text_align(s_action_text, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(s_action_text);
  if (lv_obj_add_event_cb(s_action, clicked, LV_EVENT_CLICKED, NULL) == NULL)
    goto cleanup;
  s_timer = lv_timer_create(refresh, POLL_MS, NULL);
  if (s_timer == NULL)
    goto cleanup;
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load(s_screen);
  refresh(NULL);
  return;
cleanup:
  ESP_LOGE(TAG, "Cannot allocate C5 update screen");
  led_signal_error();
  ui_c5_update_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = NULL;
  ui_input_set_screen_handler(input, NULL);
  ui_async_call(return_after_failure, NULL);
  notify(NOTIFY_WARNING, "C5 update display unavailable; BACK returns");
}

static void return_after_failure(void *context) {
  (void)context;
  if (ui_current_screen() == SCREEN_C5_UPDATE && s_timer == NULL)
    ui_switch_screen(SCREEN_SETTINGS_DEV);
}

static void refresh(lv_timer_t *timer) {
  (void)timer;
  if (s_timer == NULL || s_screen == NULL)
    return;
  c5_update_snapshot_t snapshot;
  c5_update_get(&snapshot);
  const char *title = "Local C5 firmware";
  const char *detail =
      "Source: /sdcard/c5/TentacleOS_C5.bin\nOnly C5 is updated. Keep power connected.";
  const char *action = "OK Review update";
  if (snapshot.is_active) {
    title = snapshot.state == C5_UPDATE_RELEASING ? "Finishing update"
            : snapshot.total == 0                 ? "Preparing C5"
            : snapshot.sent < snapshot.total      ? "Transferring firmware"
                                                  : "Verifying image";
    detail = "Do not power off or remove the microSD. The update continues independently of this "
             "screen.";
    action = "Update in progress";
  } else if (s_confirm) {
    title = "Install the SD image?";
    detail = "C5 will restart. Wi-Fi, Bluetooth and Companion disconnect. Keep power connected "
             "until the result appears.";
    action = "OK Install C5";
  } else if (snapshot.state == C5_UPDATE_COMPLETE) {
    title = "Image accepted";
    detail = "C5 accepted the image and requested a restart. Use C5 Status to check the new "
             "application before reconnecting Companion.";
    action = "OK Review another update";
  } else if (snapshot.state == C5_UPDATE_ERROR) {
    title = "Update failed";
    detail =
        "Check the SD image and C5 link. No automatic retry was made. BACK returns to settings.";
  }
  lv_label_set_text(s_title, title);
  lv_label_set_text(s_detail, detail);
  lv_label_set_text(s_action_text, action);
  if (snapshot.is_active)
    lv_obj_add_state(s_action, LV_STATE_DISABLED);
  else
    lv_obj_remove_state(s_action, LV_STATE_DISABLED);
  uint32_t percent =
      snapshot.total ? (uint32_t)((uint64_t)snapshot.sent * PERCENT_MAX / snapshot.total) : 0;
  if (percent > PERCENT_MAX)
    percent = PERCENT_MAX;
  lv_bar_set_value(s_bar, percent, LV_ANIM_OFF);
  if (!snapshot.is_active && snapshot.state == C5_UPDATE_ERROR)
    lv_label_set_text_fmt(
        s_progress, "%s (0x%X)", esp_err_to_name(snapshot.result), (unsigned)snapshot.result);
  else if (snapshot.total != 0)
    lv_label_set_text_fmt(s_progress,
                          "%lu%%  %lu / %lu bytes",
                          (unsigned long)percent,
                          (unsigned long)snapshot.sent,
                          (unsigned long)snapshot.total);
  else
    lv_label_set_text(s_progress,
                      snapshot.is_active ? "Waiting for the C5 receiver..." : "Ready when you are");
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (s_screen == NULL || s_timer == NULL) {
    if (event->action == INPUT_ACTION_PRESS && event->button == INPUT_BTN_BACK)
      ui_switch_screen(SCREEN_SETTINGS_DEV);
    return;
  }
  if ((event->action == INPUT_ACTION_PRESS || event->action == INPUT_ACTION_REPEAT) &&
      (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN)) {
    lv_obj_scroll_by(
        s_body, 0, event->button == INPUT_BTN_UP ? SCROLL_STEP : -SCROLL_STEP, LV_ANIM_OFF);
    return;
  }
  if (event->action != INPUT_ACTION_PRESS)
    return;
  c5_update_snapshot_t snapshot;
  c5_update_get(&snapshot);
  if (event->button == INPUT_BTN_BACK) {
    if (s_confirm) {
      s_confirm = false;
      refresh(NULL);
    } else {
      ui_switch_screen(SCREEN_SETTINGS_DEV);
    }
  } else if (event->button == INPUT_BTN_OK && !snapshot.is_active) {
    if (!s_confirm) {
      s_confirm = true;
      refresh(NULL);
    } else if (ui_c5_update_start_confirmed() != ESP_OK) {
      notify(NOTIFY_WARNING, "C5 update could not start");
    }
  }
}

static void clicked(lv_event_t *event) {
  (void)event;
  input_event_t press = {.action = INPUT_ACTION_PRESS, .button = INPUT_BTN_OK};
  input(&press, NULL);
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_c5_update_close();
    s_screen = NULL;
  }
}

static lv_obj_t *make_label(lv_obj_t *parent, lv_color_t color) {
  lv_obj_t *label = lv_label_create(parent);
  if (label == NULL)
    return NULL;
  lv_obj_set_width(label, lv_pct(PERCENT_MAX));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(label, color, 0);
  return label;
}
