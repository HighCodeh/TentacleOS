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

#include "system_update_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "control_skin_ui.h"
#include "keyboard_ui.h"
#include "notify_ui.h"
#include "ota_online.h"
#include "ota_service.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"

#define UPDATE_REFRESH_MS      200
#define UPDATE_MARGIN          12
#define UPDATE_PADDING         12
#define UPDATE_RADIUS          12
#define UPDATE_GAP             8
#define UPDATE_BAR_HEIGHT      12
#define UPDATE_PERCENT_MAX     100
#define UPDATE_VERSION_HEIGHT  24
#define UPDATE_ACTION_HEIGHT   36
#define UPDATE_COMPACT_PADDING 8
#define UPDATE_COMPACT_GAP     4
#define UPDATE_SOURCE_COUNT    3
#define UPDATE_SOURCE_ETHERNET 1
#define UPDATE_SOURCE_SD       2

static const char *TAG = "UPDATE_UI";
static lv_obj_t *s_screen;
static lv_obj_t *s_body;
static lv_obj_t *s_status;
static lv_obj_t *s_title;
static lv_obj_t *s_action;
static lv_obj_t *s_action_text;
static lv_obj_t *s_version;
static lv_obj_t *s_detail;
static lv_obj_t *s_progress;
static lv_obj_t *s_bar;
static lv_timer_t *s_timer;
static char s_server[OTA_ONLINE_URL_SIZE];
static unsigned s_source;
static bool s_confirm_install;
static bool s_show_snapshot;

static void refresh(lv_timer_t *timer) {
  (void)timer;
  if (s_screen == NULL)
    return;
  ota_online_snapshot_t snapshot;
  ota_online_get(&snapshot);
  ota_online_state_t state = s_show_snapshot ? snapshot.state : OTA_ONLINE_IDLE;
  const char *title = "Keep Highboy up to date";
  const char *action = "Check for updates";
  if (state == OTA_ONLINE_CURRENT) {
    title = "You're up to date";
    action = "Check again";
  } else if (state == OTA_ONLINE_NEWER_INSTALLED) {
    title = "You're ahead";
    action = "Check again";
  } else if (state == OTA_ONLINE_AVAILABLE) {
    title = "Update available";
    action = "Download update";
  } else if (state == OTA_ONLINE_READY) {
    title = "Ready to install";
    action = "Review installation";
  } else if (state == OTA_ONLINE_FAILED) {
    title = "Update interrupted";
    action = "Try again";
  } else if (state == OTA_ONLINE_CANCELLED) {
    title = "Update cancelled";
    action = "Check again";
  } else if (snapshot.is_busy) {
    title = state == OTA_ONLINE_CHECKING      ? "Checking for updates"
            : state == OTA_ONLINE_DOWNLOADING ? "Downloading firmware"
            : state == OTA_ONLINE_BACKING_UP  ? "Backing up your data"
                                              : "Installing firmware";
    action = "Update in progress";
  }
  if (s_source == UPDATE_SOURCE_SD && !s_show_snapshot)
    action = "Review installation";
  if (s_confirm_install) {
    title = "Install this update?";
    action = "Install now";
  }
  lv_label_set_text(s_title, title);
  lv_label_set_text_fmt(
      s_action_text, "%s  %s", snapshot.is_busy ? LV_SYMBOL_REFRESH : LV_SYMBOL_OK, action);
  lv_obj_set_style_opa(s_action, snapshot.is_busy ? LV_OPA_50 : LV_OPA_COVER, 0);
  lv_label_set_text_fmt(s_version,
                        "Installed  %s%s%s",
                        ota_get_current_version(),
                        s_show_snapshot && snapshot.version[0] ? "\nServer      " : "",
                        s_show_snapshot && snapshot.version[0] ? snapshot.version : "");
  const char *source = s_source == UPDATE_SOURCE_SD         ? "microSD / P4"
                       : s_source == UPDATE_SOURCE_ETHERNET ? "Ethernet / P4 + C5"
                                                            : "Wi-Fi / P4 + C5";
  lv_label_set_text_fmt(s_detail,
                        "%s\n%s",
                        source,
                        s_source == UPDATE_SOURCE_SD ? OTA_UPDATE_PATH
                        : s_server[0]                ? s_server
                                                     : "No update server configured");
  lv_label_set_text(s_status,
                    s_confirm_install
                        ? (snapshot.is_migration
                               ? "Apps and data will move. Connect power and keep microSD inserted."
                               : "C5 updates first, then P4 restarts. Keep power connected.")
                    : s_show_snapshot              ? snapshot.message
                    : s_source == UPDATE_SOURCE_SD ? "Install an image saved on microSD."
                                                   : "Check the server for a new release.");
  bool show_progress = snapshot.is_busy && s_show_snapshot;
  if (show_progress) {
    lv_obj_add_flag(s_version, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(s_version, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
  }
  if (show_progress) {
    lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_progress, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_progress, LV_OBJ_FLAG_HIDDEN);
  }
  lv_bar_set_value(s_bar, snapshot.percent, LV_ANIM_OFF);
  if (snapshot.total)
    lv_label_set_text_fmt(
        s_progress, "%u%%  /  %lu KiB", snapshot.percent, (unsigned long)(snapshot.total / 1024));
  else
    lv_label_set_text(s_progress, "Connecting / preparing...");
}

void ui_system_update_close(void) {
  ota_online_cancel();
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  keyboard_close();
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_system_update_close();
  s_body = NULL;
  s_screen = s_status = s_version = s_detail = s_progress = s_bar = NULL;
  s_title = s_action = s_action_text = NULL;
}

static void server_submitted(const char *text, void *context) {
  (void)context;
  if (s_screen == NULL)
    return;
  char origin[OTA_ONLINE_URL_SIZE];
  if (ota_online_normalize_server(text, origin, sizeof(origin)) != ESP_OK) {
    notify(NOTIFY_WARNING, "Enter a host or IP, with optional :port");
    return;
  }
  const char *value = strstr(text, "://") ? origin : strstr(origin, "://") + 3;
  snprintf(s_server, sizeof(s_server), "%s", value);
  s_show_snapshot = s_confirm_install = false;
  refresh(NULL);
}

static void update_input(const input_event_t *event, void *context) {
  (void)context;
  if (event->action != INPUT_ACTION_PRESS || keyboard_is_open())
    return;
  ota_online_snapshot_t snapshot;
  ota_online_get(&snapshot);
  if (event->button == INPUT_BTN_BACK) {
    if (s_confirm_install) {
      s_confirm_install = false;
      refresh(NULL);
    } else if (snapshot.is_busy) {
      ota_online_cancel();
    } else {
      ui_switch_screen(SCREEN_SETTINGS_DEV);
    }
    return;
  }
  if (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) {
    ui_scroll_move(s_body, event->button == INPUT_BTN_UP ? -UI_SCROLL_STEP : UI_SCROLL_STEP);
    return;
  }
  if (snapshot.is_busy || s_timer == NULL)
    return;
  if (event->button == INPUT_BTN_RIGHT) {
    keyboard_config_t config = {.title = "Update host / IP",
                                .initial = s_server,
                                .max_chars = sizeof(s_server) - 1,
                                .min_chars = 1,
                                .mode = KEYBOARD_TEXT};
    keyboard_open_config(&config, server_submitted, NULL);
    return;
  }
  if (event->button == INPUT_BTN_LEFT) {
    s_source = (s_source + 1) % UPDATE_SOURCE_COUNT;
    s_confirm_install = s_show_snapshot = false;
    refresh(NULL);
    return;
  }
  if (event->button != INPUT_BTN_OK)
    return;
  ota_online_action_t action = OTA_ONLINE_CHECK;
  if (s_source == UPDATE_SOURCE_SD || (s_show_snapshot && snapshot.state == OTA_ONLINE_READY)) {
    if (!s_confirm_install) {
      s_confirm_install = true;
      refresh(NULL);
      return;
    }
    action = s_source == UPDATE_SOURCE_SD ? OTA_ONLINE_LOCAL : OTA_ONLINE_INSTALL;
  } else if (s_show_snapshot && snapshot.state == OTA_ONLINE_AVAILABLE) {
    action = OTA_ONLINE_DOWNLOAD;
  }
  s_confirm_install = false;
  esp_err_t error = ota_online_start(action, s_server, s_source == UPDATE_SOURCE_ETHERNET);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Cannot start update: %s", esp_err_to_name(error));
    notify(NOTIFY_WARNING,
           error == ESP_ERR_INVALID_ARG ? "Set a valid host or IP with RIGHT"
                                        : esp_err_to_name(error));
    return;
  }
  s_show_snapshot = true;
  refresh(NULL);
}

static void action_clicked(lv_event_t *event) {
  (void)event;
  input_event_t input = {.action = INPUT_ACTION_PRESS, .button = INPUT_BTN_OK};
  update_input(&input, NULL);
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *object = lv_label_create(parent);
  if (object == NULL)
    return NULL;
  lv_obj_set_width(object, lv_pct(100));
  lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(object, font, 0);
  lv_obj_set_style_text_color(object, color, 0);
  return object;
}

void ui_system_update_open(void) {
  ui_system_update_close();
  s_confirm_install = s_show_snapshot = false;
  ota_online_load_server(s_server, sizeof(s_server));
  ota_online_snapshot_t previous;
  ota_online_get(&previous);
  s_show_snapshot = previous.state != OTA_ONLINE_IDLE;
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "FIRMWARE UPDATE", "/assets/icons/system_update.bin");
  ui_chrome_footer(s_screen,
                   LV_SYMBOL_LEFT " Source   " LV_SYMBOL_RIGHT " Host   " LV_SYMBOL_LEFT " Back");
  lv_obj_t *body =
      control_skin_card_create(s_screen,
                               ui_screen_w() - UPDATE_MARGIN * 2,
                               ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H -
                                   UPDATE_GAP * 3 - UPDATE_ACTION_HEIGHT);
  s_body = body;
  if (body == NULL)
    goto cleanup;
  ui_scroll_vertical(body);
  lv_obj_set_pos(body, UPDATE_MARGIN, UI_CHROME_HEADER_H + UPDATE_GAP);
  lv_obj_set_size(body,
                  ui_screen_w() - UPDATE_MARGIN * 2,
                  ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - UPDATE_GAP * 3 -
                      UPDATE_ACTION_HEIGHT);
  lv_obj_set_style_bg_color(body, current_theme.bg_secondary, 0);
  lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(body, current_theme.border_accent, 0);
  lv_obj_set_style_border_width(body, 1, 0);
  lv_obj_set_style_radius(body, UPDATE_RADIUS, 0);
  lv_obj_set_style_pad_all(
      body, ui_screen_w() > ui_screen_h() ? UPDATE_COMPACT_PADDING : UPDATE_PADDING, 0);
  lv_obj_set_style_pad_row(
      body, ui_screen_w() > ui_screen_h() ? UPDATE_COMPACT_GAP : UPDATE_GAP, 0);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  s_title = label(body, &lv_font_montserrat_16, current_theme.border_accent);
  s_version = label(body, &lv_font_montserrat_12, current_theme.text_main);
  s_detail = label(body, &lv_font_montserrat_12, current_theme.text_secondary);
  s_bar = control_skin_progress_create(body);
  s_progress = label(body, &lv_font_montserrat_12, current_theme.border_accent);
  s_status = label(body, &lv_font_montserrat_12, current_theme.text_main);
  s_action =
      control_skin_card_create(s_screen, ui_screen_w() - UPDATE_MARGIN * 2, UPDATE_ACTION_HEIGHT);
  if (s_action == NULL)
    goto cleanup;
  lv_obj_set_pos(s_action,
                 UPDATE_MARGIN,
                 ui_screen_h() - UI_CHROME_FOOTER_H - UPDATE_GAP - UPDATE_ACTION_HEIGHT);
  lv_obj_set_style_bg_color(s_action, current_theme.bg_secondary, 0);
  lv_obj_set_style_border_color(s_action, current_theme.border_accent, 0);
  lv_obj_set_style_border_width(s_action, 2, 0);
  lv_obj_set_style_radius(s_action, UPDATE_RADIUS, 0);
  lv_obj_set_style_pad_all(s_action, 0, 0);
  lv_obj_remove_flag(s_action, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_action, action_clicked, LV_EVENT_CLICKED, NULL);
  s_action_text = label(s_action, &lv_font_montserrat_14, current_theme.text_main);
  if (s_action_text == NULL)
    goto cleanup;
  lv_obj_set_style_text_align(s_action_text, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(s_action_text);
  if (s_title == NULL || s_version == NULL || s_detail == NULL || s_bar == NULL ||
      s_progress == NULL || s_status == NULL)
    goto cleanup;
  lv_obj_set_size(s_bar, lv_pct(100), UPDATE_BAR_HEIGHT);
  lv_bar_set_range(s_bar, 0, UPDATE_PERCENT_MAX);
  s_timer = lv_timer_create(refresh, UPDATE_REFRESH_MS, NULL);
  if (s_timer == NULL)
    goto cleanup;
  ui_input_set_screen_handler(update_input, NULL);
  ui_screen_load(s_screen);
  refresh(s_timer);
  return;
cleanup:
  ESP_LOGE(TAG, "Cannot allocate update screen");
  ui_system_update_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  ui_switch_screen(SCREEN_SETTINGS_DEV);
  notify(NOTIFY_WARNING, "Update display unavailable");
}
