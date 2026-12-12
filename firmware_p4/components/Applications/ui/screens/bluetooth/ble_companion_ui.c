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

#include "ble_companion_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

#include "companion_session.h"
#include "c5_status_ui.h"
#include "c5_update_ui.h"
#include "notify_ui.h"
#include "power_policy.h"
#include "host_link_sec.h"
#include "led_control.h"
#include "psk_qr_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_list.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

static const char *TAG = "COMPANION_UI";

#define COMPANION_POLL_MS     200
#define COMPANION_ICON        "/assets/icons/app_shortcut.bin"
#define COMPANION_CONTENT_PAD 12
#define COMPANION_ROW_HEIGHT  76
#define COMPANION_ROW_GAP     10
#define COMPANION_GLYPH_SIZE  36
#define COMPANION_URL_SIZE    128
#define COMPANION_STATUS_SIZE 80

static lv_obj_t *s_screen;
static lv_obj_t *s_body;
static lv_obj_t *s_footer;
static lv_obj_t *s_pair_view;
static lv_obj_t *s_rows[COMPANION_TRANSPORT_COUNT];
static lv_timer_t *s_timer;
static companion_transport_t s_selected;
static companion_session_state_t s_drawn_state = COMPANION_SESSION_COUNT;
static bool s_has_started;
static bool s_wants_exit;
static bool s_start_failed;
static bool s_can_start;
static esp_err_t s_drawn_error;
static char s_drawn_address[SPI_HOST_WEB_IP_LEN];

static void input(const input_event_t *event, void *context);
static void poll(lv_timer_t *timer);
static void show_selection(void);
static void show_session(const companion_session_snapshot_t *snapshot);
static void deleted(lv_event_t *event);

static lv_obj_t *
label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *object = lv_label_create(parent);
  if (object == NULL) {
    ESP_LOGE(TAG, "Cannot allocate Companion label");
    return NULL;
  }
  lv_label_set_text(object, text);
  lv_obj_set_width(object, lv_pct(100));
  lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(object, color, 0);
  lv_obj_set_style_text_font(object, font, 0);
  return object;
}

void ui_companion_pairing_open(void) {
  ui_companion_pairing_stop();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot create Companion screen");
    led_signal_error();
    return;
  }
  ui_chrome_header(s_screen, "COMPANION", COMPANION_ICON);
  s_footer = ui_chrome_footer(s_screen, "UP/DOWN choose   OK open");
  s_body = ui_list_create(s_screen);
  s_selected = COMPANION_TRANSPORT_BLE;
  s_has_started = false;
  s_wants_exit = false;
  s_start_failed = false;
  s_can_start = true;
  s_drawn_error = ESP_OK;
  s_drawn_state = COMPANION_SESSION_COUNT;
  memset(s_drawn_address, 0, sizeof(s_drawn_address));
  ui_input_set_screen_handler(input, NULL);
  if (s_body == NULL || s_footer == NULL) {
    s_can_start = false;
    ESP_LOGE(TAG, "Cannot allocate Companion layout");
    led_signal_error();
    ui_screen_load_owned(&s_screen, s_screen);
    return;
  }
  show_selection();
  s_timer = lv_timer_create(poll, COMPANION_POLL_MS, NULL);
  if (s_timer == NULL || lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL) == NULL) {
    if (s_timer != NULL)
      lv_timer_delete(s_timer);
    s_timer = NULL;
    ESP_LOGE(TAG, "Cannot register Companion lifecycle resources");
    led_signal_error();
    ui_chrome_footer_set_text(s_footer, "Unavailable   BACK exit");
  }
  ui_screen_load_owned(&s_screen, s_screen);
}

void ui_companion_pairing_stop(void) {
  companion_session_stop();
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  s_pair_view = NULL;
  memset(s_rows, 0, sizeof(s_rows));
}

static void deleted(lv_event_t *event) {
  (void)event;
  ui_companion_pairing_stop();
  s_body = s_footer = NULL;
}

static void show_selection(void) {
  lv_obj_clean(s_body);
  s_pair_view = NULL;
  lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(s_body, COMPANION_CONTENT_PAD, 0);
  lv_obj_set_style_pad_row(s_body, COMPANION_ROW_GAP, 0);
  label(s_body, "Choose how to connect", &lv_font_montserrat_14, current_theme.text_secondary);
  const char *names[] = {"Bluetooth", "Web browser"};
  const char *details[] = {"Pair with the Companion app", "Start Highboy hotspot"};
  for (unsigned index = 0; index < COMPANION_TRANSPORT_COUNT; index++) {
    ui_list_entry_t entry = {.title = names[index], .detail = details[index]};
    ui_list_row_t row = ui_list_row_create(s_body, &entry);
    s_rows[index] = row.root;
    if (row.root == NULL) {
      s_can_start = false;
      ESP_LOGE(TAG, "Cannot allocate Companion transport row");
      led_signal_error();
      ui_chrome_footer_set_text(s_footer, "Unavailable   BACK exit");
      return;
    }
    lv_obj_set_height(row.root, COMPANION_ROW_HEIGHT);
    ui_list_row_focus(row.root, index == s_selected);
  }
  ui_chrome_footer_set_text(s_footer, "UP/DOWN choose   OK open");
}

static void show_session(const companion_session_snapshot_t *snapshot) {
  lv_obj_clean(s_body);
  s_pair_view = NULL;
  lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_body, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_all(s_body, COMPANION_CONTENT_PAD, 0);
  lv_obj_set_style_pad_row(s_body, COMPANION_ROW_GAP, 0);
  if (snapshot->state == COMPANION_SESSION_WAITING) {
    char key[HOST_LINK_PSK_HEX_SIZE], url[COMPANION_URL_SIZE];
    bool is_web = snapshot->transport == COMPANION_TRANSPORT_WEB;
    bool has_key = !is_web && host_link_sec_get_psk_hex(key, sizeof(key)) == ESP_OK;
    snprintf(url, sizeof(url), "http://%s/", snapshot->address);
    char status[COMPANION_STATUS_SIZE];
    if (is_web)
      snprintf(status, sizeof(status), "http://%s", snapshot->address);
    else
      snprintf(status, sizeof(status), "Waiting for Companion app");
    lv_obj_set_style_pad_all(s_body, 0, 0);
    s_pair_view = psk_qr_ui_create_link(s_body, has_key ? key : NULL, status, is_web ? url : NULL);
    memset(key, 0, sizeof(key));
    memset(url, 0, sizeof(url));
    if (s_pair_view == NULL) {
      s_wants_exit = true;
      companion_session_stop();
      ui_chrome_footer_set_text(s_footer, "Low memory   Stopping session");
      return;
    }
    ui_chrome_footer_set_text(s_footer,
                              is_web ? "OK QR / URL   BACK stop" : "OK QR / key   BACK stop");
    return;
  }
  const char *title = "Starting Companion";
  const char *detail = "Preparing the connection...";
  const char *glyph = LV_SYMBOL_REFRESH;
  if (snapshot->state == COMPANION_SESSION_CONNECTED) {
    title = "You're connected";
    detail = snapshot->transport == COMPANION_TRANSPORT_WEB
                 ? "Control Highboy in your browser.\nBACK ends this session."
                 : "Control Highboy in the app.\nBACK ends this session.";
    glyph = LV_SYMBOL_OK;
  } else if (snapshot->state == COMPANION_SESSION_STOPPING) {
    title = "Ending session";
    detail = "Stopping remote tools and\nreleasing the connection...";
  } else if (snapshot->state == COMPANION_SESSION_ERROR) {
    title = "Could not connect";
    detail = snapshot->transport == COMPANION_TRANSPORT_WEB
                 ? "Close other Wi-Fi tools\nand try again."
                 : "Close other Bluetooth tools\nand try again.";
    glyph = LV_SYMBOL_WARNING;
  }
  lv_obj_t *seal = label(s_body, glyph, &lv_font_montserrat_24, current_theme.border_accent);
  if (seal != NULL)
    lv_obj_set_height(seal, COMPANION_GLYPH_SIZE);
  label(s_body, title, &lv_font_montserrat_16, current_theme.text_main);
  label(s_body, detail, &lv_font_montserrat_12, current_theme.text_secondary);
  if (snapshot->error != ESP_OK)
    label(s_body,
          esp_err_to_name(snapshot->error),
          &lv_font_montserrat_12,
          current_theme.text_secondary);
  ui_chrome_footer_set_text(s_footer, snapshot->is_exclusive ? "BACK  Stop" : "BACK  Return");
}

static void poll(lv_timer_t *timer) {
  (void)timer;
  if (!s_has_started || s_start_failed)
    return;
  companion_session_snapshot_t snapshot;
  companion_session_get(&snapshot);
  companion_c5_action_t c5_action = companion_session_take_c5_request();
  if (c5_action != COMPANION_C5_ACTION_NONE) {
    s_has_started = false;
    if (c5_action == COMPANION_C5_ACTION_CONSOLE) {
      ui_switch_screen(SCREEN_C5_CONSOLE);
      return;
    }
    if (c5_action == COMPANION_C5_ACTION_UPDATE) {
      ui_switch_screen(SCREEN_C5_UPDATE);
      esp_err_t error = ui_c5_update_start_confirmed();
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "C5 update handoff failed: %s", esp_err_to_name(error));
        led_signal_warning();
        notify(NOTIFY_WARNING, "C5 update could not start");
      }
      return;
    }
    ui_switch_screen(SCREEN_C5_STATUS);
    c5_status_action_t action = c5_action == COMPANION_C5_ACTION_SYNC ? C5_STATUS_ACTION_SYNC
                                : c5_action == COMPANION_C5_ACTION_REBOOT
                                    ? C5_STATUS_ACTION_REBOOT
                                    : C5_STATUS_ACTION_DOWNLOAD;
    esp_err_t error = ui_c5_status_run_maintenance(action);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "C5 maintenance handoff failed: %s", esp_err_to_name(error));
      led_signal_warning();
      notify(NOTIFY_WARNING, "C5 maintenance could not start");
    }
    return;
  }
  if (companion_session_take_power_off_request()) {
    s_has_started = false;
    ui_switch_screen(SCREEN_POWER);
    power_policy_shutdown_confirmed();
    return;
  }
  if (companion_session_take_deep_sleep_request()) {
    s_has_started = false;
    ui_switch_screen(SCREEN_DEEP_SLEEP);
    return;
  }
  if (s_wants_exit && !snapshot.is_exclusive) {
    s_has_started = false;
    ui_switch_screen(SCREEN_BLE_MENU);
    return;
  }
  if (snapshot.state == s_drawn_state && snapshot.error == s_drawn_error &&
      strcmp(snapshot.address, s_drawn_address) == 0)
    return;
  s_drawn_state = snapshot.state;
  s_drawn_error = snapshot.error;
  memcpy(s_drawn_address, snapshot.address, sizeof(s_drawn_address));
  show_session(&snapshot);
  if (snapshot.state == COMPANION_SESSION_CONNECTED)
    ui_feedback(UI_FB_READ);
  else if (snapshot.state == COMPANION_SESSION_ERROR) {
    ESP_LOGW(TAG, "Companion unavailable: %s", esp_err_to_name(snapshot.error));
    led_signal_warning();
  }
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (event->action != INPUT_ACTION_PRESS)
    return;
  if (event->button == INPUT_BTN_BACK) {
    if (s_has_started && companion_session_is_exclusive()) {
      s_wants_exit = true;
      companion_session_stop();
      ui_chrome_footer_set_text(s_footer, "Stopping remote tools...");
    } else {
      ui_switch_screen(SCREEN_BLE_MENU);
    }
    return;
  }
  if (s_has_started) {
    if (event->button == INPUT_BTN_OK && s_pair_view != NULL)
      psk_qr_ui_toggle_key(s_pair_view);
    return;
  }
  if (!s_can_start)
    return;
  if (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) {
    s_selected =
        s_selected == COMPANION_TRANSPORT_BLE ? COMPANION_TRANSPORT_WEB : COMPANION_TRANSPORT_BLE;
    for (unsigned index = 0; index < COMPANION_TRANSPORT_COUNT; index++)
      ui_list_row_focus(s_rows[index], index == s_selected);
    lv_obj_scroll_to_view(s_rows[s_selected], LV_ANIM_ON);
  } else if (event->button == INPUT_BTN_OK && s_timer != NULL) {
    esp_err_t error = companion_session_start(s_selected);
    s_has_started = true;
    if (error != ESP_OK) {
      s_start_failed = true;
      companion_session_snapshot_t snapshot = {
          .state = COMPANION_SESSION_ERROR, .transport = s_selected, .error = error};
      s_drawn_state = snapshot.state;
      show_session(&snapshot);
      ESP_LOGW(TAG, "Cannot start Companion: %s", esp_err_to_name(error));
      led_signal_warning();
    } else {
      poll(s_timer);
    }
  }
}
