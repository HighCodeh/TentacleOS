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

#include "nfc_config_ui.h"

#include <stdio.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"

#include "led_control.h"
#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "nfc_config_service.h"
#include "notify_ui.h"
#include "ui_manager.h"
#include "ui_theme.h"

#define CONFIG_REFRESH_MS      100U
#define CONFIG_MESSAGE_BYTES   192U
#define CONFIG_GUARD_SLOW_US   5000U
#define CONFIG_GUARD_NORMAL_US 1000U
#define CONFIG_POLL_COUNT      3

typedef enum { CFG_FIELD, CFG_POLL, CFG_AAT, CFG_DIAG, CFG_COUNT } nfc_config_row_t;

static const char *TAG = "NFC_CONFIG_UI";
static const char *const POLL_NAMES[] = {"Slow", "Normal", "Fast"};
static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static nfc_config_status_t s_status;
static nfc_config_operation_t s_requested;
static bool s_waiting;
static bool s_has_session;
static const char s_owner;

static void input(const input_event_t *event, void *context);
static void refresh(lv_timer_t *timer);
static void deleted(lv_event_t *event);
static void request(nfc_config_operation_t operation);
static int poll_index(void);

void ui_nfc_config_close(void) {
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (s_has_session) {
    esp_err_t error = nfc_config_service_stop(&s_owner);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Configuration stop failed: %s", esp_err_to_name(error));
      led_signal_warning();
    }
    s_has_session = false;
  }
  s_waiting = false;
}

void ui_nfc_config_open(void) {
  ui_nfc_config_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = lv_obj_create(NULL);
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot allocate configuration screen");
    led_signal_error();
    return;
  }
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  lv_obj_set_style_bg_color(s_screen, current_theme.screen_base, 0);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
  s_status = (nfc_config_status_t){0};
  s_menu = menu_component_create(s_screen, "NFC Config", "/assets/icons/settings.bin");
  bool has_controls = s_menu.screen != NULL;
  if (has_controls) {
    has_controls =
        menu_component_add_toggle(
            &s_menu, "/assets/icons/power_settings_new.bin", "RF field (13.56 MHz)", false) != NULL;
    has_controls &= menu_component_add_selector(
                        &s_menu, "/assets/icons/autorenew.bin", "Poll rate", "Reading...") != NULL;
    has_controls &= menu_component_add_item(&s_menu,
                                            "/assets/icons/settings_input_antenna.bin",
                                            "RF regulator auto") != NULL;
    has_controls &= menu_component_add_item(
                        &s_menu, "/assets/icons/troubleshoot.bin", "Bus Diagnostic") != NULL;
  }
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  if (has_controls)
    s_timer = lv_timer_create(refresh, CONFIG_REFRESH_MS, NULL);
  esp_err_t error = s_timer == NULL ? ESP_ERR_NO_MEM : nfc_config_service_start(&s_owner);
  if (error != ESP_OK) {
    ui_nfc_config_close();
    ESP_LOGW(TAG, "Configuration unavailable: %s", esp_err_to_name(error));
    led_signal_warning();
    notify(NOTIFY_WARNING, "NFC unavailable; BACK to exit");
    return;
  }
  s_has_session = true;
  menu_component_set_hint(&s_menu, "Starting NFC   BACK exit");
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_nfc_config_close();
  s_screen = NULL;
}

static int poll_index(void) {
  if (s_status.fdt_min_us != 0 || s_status.validate_fdt)
    return -1;
  if (s_status.guard_time_us == CONFIG_GUARD_SLOW_US)
    return 0;
  if (s_status.guard_time_us == CONFIG_GUARD_NORMAL_US)
    return 1;
  return s_status.guard_time_us == 0 ? CONFIG_POLL_COUNT - 1 : -1;
}

static void request(nfc_config_operation_t operation) {
  if (!s_has_session || !s_status.ready || s_status.busy || s_waiting)
    return;
  esp_err_t error = nfc_config_service_request(&s_owner, operation);
  if (error != ESP_OK) {
    notify(NOTIFY_WARNING, "NFC busy; try again");
    return;
  }
  s_requested = operation;
  s_waiting = true;
  menu_component_set_hint(&s_menu, "Working   BACK exit");
}

static void refresh(lv_timer_t *timer) {
  (void)timer;
  nfc_config_status_t status;
  if (!s_has_session || nfc_config_service_status(&s_owner, &status) != ESP_OK)
    return;
  bool completed = s_waiting && status.revision != s_status.revision;
  bool failed_start = s_status.error != status.error && !status.ready && status.error != ESP_OK;
  s_status = status;
  menu_component_set_toggle(&s_menu, CFG_FIELD, status.field_on);
  int index = poll_index();
  menu_component_set_selector_value(
      &s_menu,
      CFG_POLL,
      !status.ready ? (status.running && !status.stopping ? "Starting..." : "Unavailable")
      : index < 0   ? "Custom"
                    : POLL_NAMES[index]);
  menu_component_set_hint(&s_menu,
                          status.stopping ? "Stopping NFC   BACK exit"
                          : !status.ready ? (status.running ? "Starting NFC   BACK exit"
                                                            : "NFC unavailable   BACK exit")
                          : status.busy   ? "Working   BACK exit"
                                          : "LEFT/RIGHT change   OK select");
  if (completed) {
    s_waiting = false;
    if (status.error != ESP_OK) {
      notify(NOTIFY_WARNING, "NFC operation failed");
    } else if (s_requested == NFC_CONFIG_DIAGNOSTIC && status.diagnostic_valid) {
      char message[CONFIG_MESSAGE_BYTES];
      snprintf(message,
               sizeof(message),
               "ST25R3916 online\nID 0x%02X   amplitude %u\nregulator %u mV (%s)\ncurrent limit %s",
               status.identity,
               status.amplitude,
               status.regulator_mv,
               status.manual_regulator ? "manual" : "auto",
               status.current_limit ? "yes" : "no");
      msgbox_open(LV_SYMBOL_OK, message, NULL, NULL, NULL);
    } else {
      notify(NOTIFY_SAVED, "NFC configuration applied");
    }
  } else if (failed_start) {
    notify(NOTIFY_WARNING, "NFC unavailable; BACK to exit");
  }
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  bool press = event->action == INPUT_ACTION_PRESS;
  bool navigate = press || event->action == INPUT_ACTION_REPEAT;
  int selected = menu_component_get_selected(&s_menu);
  if (event->button == INPUT_BTN_BACK && press) {
    ui_switch_screen(SCREEN_NFC_MENU);
  } else if (event->button == INPUT_BTN_DOWN && navigate) {
    menu_component_next(&s_menu);
  } else if (event->button == INPUT_BTN_UP && navigate) {
    menu_component_prev(&s_menu);
  } else if ((event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT) && press) {
    if (selected == CFG_POLL) {
      int index = poll_index();
      int direction = event->button == INPUT_BTN_LEFT ? -1 : 1;
      index = index < 0 ? 0 : (index + direction + CONFIG_POLL_COUNT) % CONFIG_POLL_COUNT;
      request((nfc_config_operation_t)(NFC_CONFIG_POLL_SLOW + index));
    } else if (event->button == INPUT_BTN_LEFT) {
      ui_switch_screen(SCREEN_NFC_MENU);
    }
  } else if (event->button == INPUT_BTN_OK && press) {
    if (selected == CFG_FIELD)
      request(s_status.field_on ? NFC_CONFIG_FIELD_OFF : NFC_CONFIG_FIELD_ON);
    else if (selected == CFG_AAT)
      request(NFC_CONFIG_REGULATOR_AUTO);
    else if (selected == CFG_DIAG)
      request(NFC_CONFIG_DIAGNOSTIC);
  }
}
