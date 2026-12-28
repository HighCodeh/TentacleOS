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

#include "quartermaster_ui.h"

#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "led_control.h"
#include "lvgl_glue.h"
#include "notify_ui.h"
#include "qm_ui.h"
#include "quartermaster_service.h"
#include "quartermaster_radio.h"
#include "quartermaster_node.h"
#include "quartermaster_preferences.h"
#include "quartermaster_upload.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "ui_theme.h"

#define QM_NATIVE_REFRESH_MS 100U
#define QM_NATIVE_PAGES      5U
#define QM_NATIVE_US_PER_MS  1000U
static const char *TAG = "QUARTERMASTER_UI";
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static bool s_restore_landscape, s_rotation_owned, s_exit_confirm, s_leaving;
EXT_RAM_BSS_ATTR static qm_snapshot_t s_view;
static void refresh(lv_timer_t *timer);
static void input(const input_event_t *event, void *context);

static qm_ui_palette_t palette(void) {
  qm_ui_palette_t value = {.background = lv_color_to_u32(current_theme.screen_base) & 0xffffff,
                           .surface = lv_color_to_u32(current_theme.bg_secondary) & 0xffffff,
                           .accent = lv_color_to_u32(ui_theme_get_accent()) & 0xffffff,
                           .text = lv_color_to_u32(current_theme.text_main) & 0xffffff,
                           .muted = lv_color_to_u32(current_theme.text_secondary) & 0xffffff,
                           .rule = lv_color_to_u32(current_theme.border_inactive) & 0xffffff,
                           .warning = UI_COL_WARNING};
  qm_theme_palette(quartermaster_preferences_theme(), &value);
  return value;
}
static bool node_action(unsigned action, unsigned value) {
  esp_err_t error = quartermaster_node_control(QUARTERMASTER_OWNER_NATIVE, action, value);
  qm_node_view_t view;
  quartermaster_node_snapshot(&view);
  qm_ui_node_status(&view);
  if (error != ESP_OK && error != ESP_ERR_NOT_SUPPORTED)
    notify(NOTIFY_WARNING, "Save drive / close Wi-Fi first");
  return error == ESP_OK;
}
static bool theme_save(unsigned theme) {
  if (quartermaster_preferences_set_theme(theme) != ESP_OK)
    return false;
  qm_ui_palette_t colors = palette();
  qm_ui_retheme(&colors);
  return true;
}
static bool upload_action(qm_upload_action_t action, uint32_t id, unsigned site) {
  esp_err_t error =
      action == QM_UPLOAD_LIST_ACTION ? quartermaster_upload_list(QUARTERMASTER_OWNER_NATIVE, id)
      : action == QM_UPLOAD_START_ACTION
          ? quartermaster_upload_start(QUARTERMASTER_OWNER_NATIVE, id, (qm_site_t)site)
          : quartermaster_upload_cancel(QUARTERMASTER_OWNER_NATIVE);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Upload control unavailable: %s", esp_err_to_name(error));
    led_signal_warning();
    notify(NOTIFY_WARNING, "Log or upload service busy");
  }
  qm_upload_view_t view;
  quartermaster_upload_snapshot(&view);
  qm_ui_upload_status(&view);
  return error == ESP_OK;
}
static void key_status(void) {
  qm_credentials_status_t status;
  quartermaster_preferences_status(&status);
  qm_ui_credentials(&status);
}
static bool key_save(qm_credential_t field, const char *value, size_t length) {
  esp_err_t error = quartermaster_preferences_set(field, value, length);
  key_status();
  return error == ESP_OK;
}
static void action(qm_action_t value) {
  if (value == QM_ACTION_KEYS_REFRESH) {
    key_status();
    return;
  }
  esp_err_t error = ESP_ERR_NOT_SUPPORTED;
  if (value == QM_ACTION_START)
    error = quartermaster_service_start(QUARTERMASTER_OWNER_NATIVE);
  else if (value == QM_ACTION_STOP) {
    error = quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE, QUARTERMASTER_STOP);
    s_leaving = error == ESP_OK && s_exit_confirm;
  } else if (value == QM_ACTION_PAUSE)
    error = quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE, QUARTERMASTER_PAUSE);
  else if (value == QM_ACTION_QUIET)
    error = quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE, QUARTERMASTER_QUIET);
  else if (value == QM_ACTION_BAUD)
    error = quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE, QUARTERMASTER_BAUD);
  else if (value >= QM_ACTION_SDR_DOWN && value <= QM_ACTION_SDR_GAIN) {
    error = quartermaster_radio_control(
        QUARTERMASTER_OWNER_NATIVE,
        (quartermaster_radio_control_t)(QUARTERMASTER_SDR_DOWN + value - QM_ACTION_SDR_DOWN));
  } else if (value >= QM_ACTION_LORA && value <= QM_ACTION_SDR_TUNE) {
    quartermaster_radio_control_t control =
        value == QM_ACTION_LORA ? (quartermaster_radio_owner(false) != QUARTERMASTER_OWNER_NONE
                                       ? QUARTERMASTER_LORA_STOP
                                       : QUARTERMASTER_LORA_START)
        : value == QM_ACTION_LORA_PROFILE ? QUARTERMASTER_LORA_PROFILE
        : value == QM_ACTION_SDR      ? (quartermaster_radio_owner(true) != QUARTERMASTER_OWNER_NONE
                                             ? QUARTERMASTER_SDR_STOP
                                             : QUARTERMASTER_SDR_START)
        : value == QM_ACTION_SDR_MODE ? QUARTERMASTER_SDR_MODE
                                      : QUARTERMASTER_SDR_TUNE;
    error = quartermaster_radio_control(QUARTERMASTER_OWNER_NATIVE, control);
  }
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Control unavailable: %s", esp_err_to_name(error));
    led_signal_warning();
    notify(NOTIFY_WARNING, "Quartermaster busy or unavailable");
  }
}
static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    quartermaster_ui_stop();
    s_screen = NULL;
  }
}
void quartermaster_ui_open(void) {
  quartermaster_ui_stop();
  s_restore_landscape = lvgl_glue_is_landscape();
  s_rotation_owned = true;
  if (s_restore_landscape)
    lvgl_glue_toggle_rotation();
  s_exit_confirm = s_leaving = false;
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto unavailable;
  lv_obj_set_size(s_screen, ui_screen_w(), ui_screen_h());
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  qm_ui_palette_t colors = palette();
  qm_ui_configure(&colors, QM_NATIVE_PAGES);
  qm_ui_theme_status(quartermaster_preferences_theme());
  qm_ui_init(action, false);
  qm_ui_theme_handler(theme_save);
  qm_ui_node_handler(node_action);
  qm_ui_key_handler(key_save);
  qm_ui_upload_handler(upload_action);
  key_status();
  if (!qm_ui_healthy())
    goto unavailable;
  s_timer = lv_timer_create(refresh, QM_NATIVE_REFRESH_MS, NULL);
  if (s_timer == NULL)
    goto unavailable;
  ui_input_set_screen_handler(input, NULL);
  refresh(NULL);
  return;
unavailable:
  ESP_LOGE(TAG, "Cannot allocate app screen");
  led_signal_error();
  notify(NOTIFY_WARNING, "Quartermaster display unavailable");
  quartermaster_ui_stop();
  ui_input_set_screen_handler(input, NULL);
}
void quartermaster_ui_stop(void) {
  quartermaster_radio_cancel(QUARTERMASTER_OWNER_NATIVE);
  quartermaster_node_cancel(QUARTERMASTER_OWNER_NATIVE);
  quartermaster_upload_cancel(QUARTERMASTER_OWNER_NATIVE);
  quartermaster_service_control(QUARTERMASTER_OWNER_NATIVE, QUARTERMASTER_STOP);
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  qm_ui_deinit();
  if (s_rotation_owned) {
    s_rotation_owned = false;
    if (lvgl_glue_is_landscape() != s_restore_landscape)
      lvgl_glue_toggle_rotation();
  }
}
static void refresh(lv_timer_t *timer) {
  (void)timer;
  quartermaster_service_snapshot(&s_view);
  qm_node_view_t node;
  quartermaster_node_snapshot(&node);
  qm_ui_node_status(&node);
  qm_upload_view_t upload;
  quartermaster_upload_snapshot(&upload);
  qm_ui_upload_status(&upload);
  if (s_leaving && !quartermaster_service_active()) {
    s_leaving = false;
    if (s_view.storage_errors != 0) {
      ESP_LOGW(TAG, "Save incomplete; keeping the result visible");
      led_signal_warning();
      notify(NOTIFY_WARNING, "Save incomplete; review drive status");
    } else {
      ui_switch_screen(SCREEN_GAMES_MENU);
      return;
    }
  }
  qm_ui_palette_t colors = palette();
  qm_ui_theme_status(quartermaster_preferences_theme());
  qm_ui_retheme(&colors);
  qm_ui_update(&s_view, (uint32_t)(esp_timer_get_time() / QM_NATIVE_US_PER_MS));
}
static void input(const input_event_t *event, void *context) {
  (void)context;
  if (event->action != INPUT_ACTION_PRESS)
    return;
  if (event->button == INPUT_BTN_BACK && !qm_ui_healthy()) {
    ui_switch_screen(SCREEN_GAMES_MENU);
    return;
  }
  if (event->button == INPUT_BTN_BACK && !qm_ui_is_booting() && qm_ui_is_home()) {
    if (!quartermaster_service_active() ||
        quartermaster_service_owner() != QUARTERMASTER_OWNER_NATIVE) {
      ui_switch_screen(SCREEN_GAMES_MENU);
      return;
    }
    if (s_view.finishing) {
      s_leaving = true;
      return;
    }
    if (!qm_ui_confirming()) {
      s_exit_confirm = true;
      qm_ui_request_stop();
      return;
    }
    s_exit_confirm = false;
  }
  switch (event->button) {
    case INPUT_BTN_LEFT:
      qm_ui_key(QM_KEY_LEFT);
      break;
    case INPUT_BTN_RIGHT:
      qm_ui_key(QM_KEY_RIGHT);
      break;
    case INPUT_BTN_UP:
      qm_ui_key(QM_KEY_UP);
      break;
    case INPUT_BTN_DOWN:
      qm_ui_key(QM_KEY_DOWN);
      break;
    case INPUT_BTN_OK:
      qm_ui_key(QM_KEY_OK);
      break;
    case INPUT_BTN_BACK:
      qm_ui_key(QM_KEY_BACK);
      break;
    default:
      break;
  }
}
