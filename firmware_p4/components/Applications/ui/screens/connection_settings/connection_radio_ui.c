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

#include "connection_radio_ui.h"

#include <string.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_netif.h"
#include "esp_log.h"

#include "connection_settings.h"
#include "keyboard_ui.h"
#include "led_control.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_manager.h"

#define SETTINGS_REFRESH_MS         100
#define SETTINGS_NUMBER_LENGTH      4
#define SETTINGS_REGION_HINT_LENGTH 80
#define SETTINGS_SSID_LENGTH        32
#define SETTINGS_GATEWAY_LENGTH     15
#define SETTINGS_GATEWAY_DEFAULT    "172.0.0.1"
#define SETTINGS_GATEWAY_LEGACY     "192.168.4.1"

static const char *TAG = "CONNECTION_RADIO_UI";

typedef enum {
  CONNECTION_RADIO_POWER,
  CONNECTION_RADIO_NAME,
  CONNECTION_RADIO_LIMIT,
  CONNECTION_RADIO_OPTION,
  CONNECTION_RADIO_GATEWAY,
  CONNECTION_RADIO_DEAUTH_TYPE,
  CONNECTION_RADIO_REGION,
  CONNECTION_RADIO_STATUS,
  CONNECTION_RADIO_COUNT
} connection_radio_row_t;

static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static lv_obj_t *s_status_label;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static tos_config_wifi_t s_wifi;
static tos_config_ble_t s_ble;
static connection_settings_kind_t s_kind;
static bool s_is_open;
static bool s_is_dirty;
static bool s_exit_requested;
static bool s_has_result;
static unsigned s_gateway_mode;
static uint32_t s_revision;
static const char *s_result;
static int32_t s_region_index;
static bool s_is_region_dirty;
static bool s_is_region_known;

static const char *deauth_type_name(uint8_t type) {
  switch (type) {
    case TOS_CONFIG_WIFI_DEAUTH_TYPE_INVALID_AUTH:
      return "Invalid auth";
    case TOS_CONFIG_WIFI_DEAUTH_TYPE_INACTIVITY:
      return "Inactivity";
    case TOS_CONFIG_WIFI_DEAUTH_TYPE_CLASS3:
      return "Class 3";
    case TOS_CONFIG_WIFI_DEAUTH_TYPE_AUTO:
      return "Auto (all types)";
    default:
      return "Auto (all types)";
  }
}

static void open(connection_settings_kind_t kind);
static void refresh(lv_timer_t *timer);
static void input(const input_event_t *event, void *context);
static void deleted(lv_event_t *event);
static void edit_text(connection_radio_row_t row);
static void submitted(const char *text, void *context);
static void changed(void);
static bool save_changes(void);
static unsigned gateway_mode_from_ip(const char *ip_addr);
static void set_gateway_mode(unsigned mode);
static void edit_gateway(void);

void ui_connection_radio_wifi_open(void) {
  open(CONNECTION_SETTINGS_WIFI);
}

void ui_connection_radio_ble_open(void) {
  open(CONNECTION_SETTINGS_BLE);
}

void ui_connection_radio_close(void) {
  if (s_is_open && s_is_dirty) {
    connection_settings_status_t status;
    connection_settings_get_status(&status);
    if (!status.is_busy)
      (void)save_changes();
  }
  s_is_open = false;
  s_exit_requested = false;
  s_is_region_dirty = false;
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (keyboard_is_open())
    keyboard_close();
  memset(s_wifi.ap.password, 0, sizeof(s_wifi.ap.password));
}

static void open(connection_settings_kind_t kind) {
  ui_connection_radio_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_kind = kind;
  s_region_index = WIFI_REGION_NOT_FOUND;
  s_is_region_known = false;
  s_is_dirty = false;
  s_exit_requested = false;
  s_has_result = false;
  connection_settings_get_config(&s_wifi, &s_ble);
  if (s_wifi.ap.ip_addr[0] == '\0')
    snprintf(s_wifi.ap.ip_addr, sizeof(s_wifi.ap.ip_addr), "%s", SETTINGS_GATEWAY_DEFAULT);
  s_gateway_mode = gateway_mode_from_ip(s_wifi.ap.ip_addr);
  connection_settings_status_t status;
  connection_settings_get_status(&status);
  s_revision = status.has_result && status.kind == kind ? status.revision - 1 : status.revision;
  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot allocate radio settings screen");
    led_signal_error();
    ui_input_set_screen_handler(input, NULL);
    return;
  }
  s_is_open = true;
  bool is_wifi = kind == CONNECTION_SETTINGS_WIFI;
  s_menu =
      menu_component_create(s_screen,
                            is_wifi ? "WI-FI SETTINGS" : "BLUETOOTH SETTINGS",
                            is_wifi ? "/assets/icons/wifi.bin" : "/assets/icons/bluetooth.bin");
  menu_component_add_selector(&s_menu, NULL, "Radio (C5)", "Checking...");
  menu_component_add_selector(&s_menu, NULL, is_wifi ? "Hotspot name" : "Device name", "");
  menu_component_add_selector(&s_menu, NULL, "Max clients", "");
  if (is_wifi)
    menu_component_add_selector(&s_menu, NULL, "Password", "");
  else
    menu_component_add_toggle(&s_menu, NULL, "Visible", s_ble.advertising);
  if (is_wifi) {
    menu_component_add_selector(&s_menu, NULL, "Gateway", SETTINGS_GATEWAY_DEFAULT);
    menu_component_add_selector(&s_menu, NULL, "Deauth type", "");
    menu_component_add_selector(&s_menu, NULL, "Region", "Reading...");
  }
  lv_obj_t *status_row = menu_component_add_item(&s_menu, NULL, "Saved settings");
  s_status_label = status_row != NULL ? lv_obj_get_child(status_row, 0) : NULL;
  unsigned expected_items = is_wifi ? CONNECTION_RADIO_COUNT : CONNECTION_RADIO_COUNT - 3U;
  if (s_menu.screen == NULL || s_menu.item_count != expected_items || s_status_label == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  s_timer = lv_timer_create(refresh, SETTINGS_REFRESH_MS, NULL);
  if (s_timer == NULL)
    goto cleanup;
  refresh(NULL);
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  return;
cleanup:
  ui_connection_radio_close();
  if (s_screen != NULL) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  ESP_LOGE(TAG, "Cannot create radio settings controls");
  notify(NOTIFY_WARNING, "Radio settings unavailable");
  ui_switch_screen(SCREEN_CONNECTION_SETTINGS);
}

static void refresh(lv_timer_t *timer) {
  (void)timer;
  if (!s_is_open)
    return;
  connection_settings_status_t status;
  connection_settings_get_status(&status);
  if (status.revision != s_revision) {
    s_revision = status.revision;
    if (s_kind == CONNECTION_SETTINGS_WIFI && status.kind == CONNECTION_SETTINGS_REGION &&
        status.has_result) {
      s_has_result = true;
      s_result = status.error == ESP_OK                  ? "Region applied and saved"
                 : status.error == ESP_ERR_INVALID_STATE ? "Region busy; stop Wi-Fi operation"
                                                         : "Region unconfirmed; refresh or retry";
      if (status.error == ESP_OK)
        s_is_region_dirty = false;
    } else if (status.kind == s_kind && status.has_result) {
      s_has_result = true;
      s_result = status.error == ESP_OK ? "Applied and saved"
                 : status.is_applied    ? "Applied; save failed"
                                        : "Failed; BACK to retry";
      if (status.is_applied) {
        connection_settings_get_config(&s_wifi, &s_ble);
        s_is_dirty = status.error != ESP_OK;
      }
      if (s_exit_requested && status.error == ESP_OK) {
        s_exit_requested = false;
        ui_switch_screen(SCREEN_CONNECTION_SETTINGS);
        return;
      }
      if (status.error != ESP_OK)
        s_exit_requested = false;
    }
  }
  bool is_wifi = s_kind == CONNECTION_SETTINGS_WIFI;
  if (is_wifi) {
    wifi_region_state_t region;
    s_is_region_known = connection_settings_get_region(&region) == ESP_OK;
    if (!s_is_region_dirty && s_is_region_known)
      s_region_index = wifi_region_find(region.code);
    const char *value = s_region_index >= 0 && (s_is_region_known || s_is_region_dirty)
                            ? WIFI_REGIONS[s_region_index].code
                            : "Unavailable";
    menu_component_set_selector_value(&s_menu, CONNECTION_RADIO_REGION, value);
  }
  char clients[SETTINGS_NUMBER_LENGTH];
  snprintf(
      clients, sizeof(clients), "%u", (unsigned)(is_wifi ? s_wifi.ap.max_conn : s_ble.max_conn));
  connection_settings_radio_state_t actual;
  connection_settings_get_radios(&actual);
  bool is_on = is_wifi ? actual.wifi_on : actual.ble_on;
  if (!s_is_dirty && actual.is_known && !status.is_busy) {
    if (is_wifi)
      s_wifi.enabled = is_on;
    else
      s_ble.enabled = is_on;
  }
  bool desired = is_wifi ? s_wifi.enabled : s_ble.enabled;
  const char *radio_text = !actual.is_known ? "Unknown" : is_on ? "On" : "Off";
  menu_component_set_selector_value(&s_menu, CONNECTION_RADIO_POWER, radio_text);
  menu_component_set_selector_value(
      &s_menu, CONNECTION_RADIO_NAME, is_wifi ? s_wifi.ap.ssid : s_ble.name);
  menu_component_set_selector_value(&s_menu, CONNECTION_RADIO_LIMIT, clients);
  if (is_wifi)
    menu_component_set_selector_value(
        &s_menu, CONNECTION_RADIO_OPTION, s_wifi.ap.password[0] ? "********" : "Open network");
  if (is_wifi) {
    const char *gateway = s_gateway_mode == 0U   ? SETTINGS_GATEWAY_DEFAULT
                          : s_gateway_mode == 1U ? SETTINGS_GATEWAY_LEGACY
                                                 : "Custom";
    menu_component_set_selector_value(&s_menu, CONNECTION_RADIO_GATEWAY, gateway);
    menu_component_set_selector_value(
        &s_menu, CONNECTION_RADIO_DEAUTH_TYPE, deauth_type_name(s_wifi.deauth_type));
  } else
    menu_component_set_toggle(&s_menu, CONNECTION_RADIO_OPTION, s_ble.advertising);
  bool radio_change = s_is_dirty && (!actual.is_known || desired != is_on);
  const char *text = status.is_busy                       ? "Applying..."
                     : s_is_region_dirty && !s_has_result ? "Region: OK to apply"
                     : radio_change ? (desired ? "On after saving" : "Off after saving")
                     : s_has_result ? s_result
                     : s_is_dirty   ? "Unsaved changes"
                                    : "Saved settings";
  if (s_status_label != NULL)
    lv_label_set_text(s_status_label, text);
  bool is_region_selected =
      is_wifi && menu_component_get_selected(&s_menu) == CONNECTION_RADIO_REGION;
  if (is_region_selected && !status.is_busy && s_region_index >= 0) {
    char hint[SETTINGS_REGION_HINT_LENGTH];
    snprintf(hint,
             sizeof(hint),
             "%s / %s",
             WIFI_REGIONS[s_region_index].name,
             s_is_region_dirty ? "OK Apply / BACK Cancel" : "L/R Country / OK Apply");
    menu_component_set_hint(&s_menu, hint);
    return;
  }
  menu_component_set_hint(&s_menu,
                          status.is_busy ? "Saving changes..."
                          : s_is_dirty   ? "OK Edit   BACK Save & exit"
                                         : "OK Edit   L/R Change   BACK");
}

static bool save_changes(void) {
  esp_err_t error = s_kind == CONNECTION_SETTINGS_WIFI ? connection_settings_request_wifi(&s_wifi)
                                                       : connection_settings_request_ble(&s_ble);
  if (error == ESP_OK) {
    s_has_result = false;
    return true;
  }
  s_has_result = true;
  s_result = "Save failed; BACK to retry";
  ESP_LOGE(TAG, "Settings request failed: %s", esp_err_to_name(error));
  notify(NOTIFY_WARNING, "Could not save radio settings");
  return false;
}

static void changed(void) {
  s_is_dirty = true;
  s_has_result = false;
  refresh(NULL);
}

static void submitted(const char *text, void *context) {
  if (!s_is_open || text == NULL)
    return;
  connection_radio_row_t row = (connection_radio_row_t)(intptr_t)context;
  size_t length = strlen(text);
  bool is_password = row == CONNECTION_RADIO_OPTION;
  bool is_gateway = row == CONNECTION_RADIO_GATEWAY;
  size_t maximum = is_password                          ? CONNECTION_SETTINGS_PASSWORD_MAX
                   : is_gateway                         ? SETTINGS_GATEWAY_LENGTH
                   : s_kind == CONNECTION_SETTINGS_WIFI ? SETTINGS_SSID_LENGTH
                                                        : CONNECTION_SETTINGS_NAME_MAX;
  esp_ip4_addr_t gateway_ip;
  if (is_gateway && (esp_netif_str_to_ip4(text, &gateway_ip) != ESP_OK || length == 0)) {
    notify(NOTIFY_WARNING, "Gateway must be a valid IPv4 address");
    return;
  }
  if (length > maximum || (!is_password && length == 0) ||
      (is_password && length != 0 && length < CONNECTION_SETTINGS_PASSWORD_MIN)) {
    notify(NOTIFY_WARNING,
           is_password ? "Password: empty or 8-63 bytes" : "Name is too long or empty");
    return;
  }
  char *destination = is_password                          ? s_wifi.ap.password
                      : is_gateway                         ? s_wifi.ap.ip_addr
                      : s_kind == CONNECTION_SETTINGS_WIFI ? s_wifi.ap.ssid
                                                           : s_ble.name;
  memcpy(destination, text, length + 1);
  if (is_gateway)
    s_gateway_mode = 2U;
  changed();
}

static void edit_text(connection_radio_row_t row) {
  bool is_password = row == CONNECTION_RADIO_OPTION;
  bool is_wifi = s_kind == CONNECTION_SETTINGS_WIFI;
  keyboard_config_t editor = {
      .title = is_password ? "Hotspot password (empty = open)"
               : is_wifi   ? "Hotspot name"
                           : "Bluetooth name",
      .initial = is_password ? s_wifi.ap.password
                 : is_wifi   ? s_wifi.ap.ssid
                             : s_ble.name,
      .max_chars = is_password ? CONNECTION_SETTINGS_PASSWORD_MAX
                   : is_wifi   ? SETTINGS_SSID_LENGTH
                               : CONNECTION_SETTINGS_NAME_MAX,
      .min_chars = is_password ? 0 : 1,
      .mode = is_password ? KEYBOARD_PASSWORD : KEYBOARD_TEXT,
  };
  keyboard_open_config(&editor, submitted, (void *)(intptr_t)row);
}

static unsigned gateway_mode_from_ip(const char *ip_addr) {
  if (ip_addr != NULL && strcmp(ip_addr, SETTINGS_GATEWAY_LEGACY) == 0)
    return 1U;
  if (ip_addr == NULL || ip_addr[0] == '\0' || strcmp(ip_addr, SETTINGS_GATEWAY_DEFAULT) == 0)
    return 0U;
  return 2U;
}

static void set_gateway_mode(unsigned mode) {
  s_gateway_mode = mode;
  if (mode == 0U)
    snprintf(s_wifi.ap.ip_addr, sizeof(s_wifi.ap.ip_addr), "%s", SETTINGS_GATEWAY_DEFAULT);
  else if (mode == 1U)
    snprintf(s_wifi.ap.ip_addr, sizeof(s_wifi.ap.ip_addr), "%s", SETTINGS_GATEWAY_LEGACY);
  changed();
}

static void edit_gateway(void) {
  keyboard_config_t editor = {
      .title = "Hotspot gateway IPv4",
      .initial = s_wifi.ap.ip_addr[0] != '\0' ? s_wifi.ap.ip_addr : SETTINGS_GATEWAY_DEFAULT,
      .max_chars = SETTINGS_GATEWAY_LENGTH,
      .min_chars = 7,
      .mode = KEYBOARD_TEXT,
  };
  keyboard_open_config(&editor, submitted, (void *)(intptr_t)CONNECTION_RADIO_GATEWAY);
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  bool is_press = event->action == INPUT_ACTION_PRESS;
  bool is_navigation = is_press || event->action == INPUT_ACTION_REPEAT;
  if (event->button == INPUT_BTN_BACK && is_press) {
    if (s_is_open && s_is_region_dirty) {
      s_is_region_dirty = false;
      s_has_result = false;
      refresh(NULL);
      return;
    }
    if (!s_is_open || !s_is_dirty) {
      ui_switch_screen(SCREEN_CONNECTION_SETTINGS);
    } else {
      connection_settings_status_t status;
      connection_settings_get_status(&status);
      s_exit_requested = status.is_busy || save_changes();
      refresh(NULL);
    }
    return;
  }
  if (!s_is_open)
    return;
  if (event->button == INPUT_BTN_UP && is_navigation)
    menu_component_prev(&s_menu);
  else if (event->button == INPUT_BTN_DOWN && is_navigation)
    menu_component_next(&s_menu);
  else if (is_press) {
    connection_settings_status_t status;
    connection_settings_get_status(&status);
    if (status.is_busy || s_timer == NULL)
      return;
    int selected = menu_component_get_selected(&s_menu);
    bool is_ok = event->button == INPUT_BTN_OK;
    bool is_change = is_ok || event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT;
    bool is_wifi = s_kind == CONNECTION_SETTINGS_WIFI;
    if (selected == CONNECTION_RADIO_REGION && is_wifi && is_change) {
      if (!s_is_region_known || s_region_index < 0) {
        s_has_result = true;
        s_result = "Region unavailable; check C5";
      } else if (is_ok) {
        esp_err_t error = connection_settings_request_region(WIFI_REGIONS[s_region_index].code);
        s_has_result = error != ESP_OK;
        s_result = "Region request failed; retry";
        if (error != ESP_OK) {
          ESP_LOGW(TAG, "Region request failed: %s", esp_err_to_name(error));
          led_signal_warning();
        }
      } else {
        int32_t step = event->button == INPUT_BTN_LEFT ? (int32_t)WIFI_REGION_COUNT - 1 : 1;
        s_region_index = (s_region_index + step) % WIFI_REGION_COUNT;
        s_is_region_dirty = true;
        s_has_result = false;
      }
    } else if (selected == CONNECTION_RADIO_POWER && is_change) {
      connection_settings_radio_state_t actual;
      connection_settings_get_radios(&actual);
      if (!actual.is_known) {
        s_has_result = true;
        s_result = "C5 state unknown; retry";
        refresh(NULL);
        return;
      }
      if (is_wifi)
        s_wifi.enabled = !s_wifi.enabled;
      else
        s_ble.enabled = !s_ble.enabled;
      changed();
    } else if (selected == CONNECTION_RADIO_LIMIT && is_change) {
      int value = is_wifi ? s_wifi.ap.max_conn : s_ble.max_conn;
      int maximum =
          is_wifi ? CONNECTION_SETTINGS_WIFI_MAX_CLIENTS : CONNECTION_SETTINGS_BLE_MAX_CLIENTS;
      value += event->button == INPUT_BTN_LEFT ? -1 : 1;
      if (value < 1)
        value = maximum;
      if (value > maximum)
        value = 1;
      if (is_wifi)
        s_wifi.ap.max_conn = value;
      else
        s_ble.max_conn = (uint8_t)value;
      changed();
    } else if (selected == CONNECTION_RADIO_OPTION && !is_wifi && is_change) {
      s_ble.advertising = !s_ble.advertising;
      changed();
    } else if (selected == CONNECTION_RADIO_GATEWAY && is_wifi && is_change) {
      if (is_ok)
        edit_gateway();
      else {
        unsigned next = (s_gateway_mode + (event->button == INPUT_BTN_RIGHT ? 1U : 2U)) % 3U;
        set_gateway_mode(next);
      }
    } else if (selected == CONNECTION_RADIO_DEAUTH_TYPE && is_wifi && is_change) {
      int type = s_wifi.deauth_type;
      type += event->button == INPUT_BTN_RIGHT ? 1 : -1;
      if (type < 0)
        type = TOS_CONFIG_WIFI_DEAUTH_TYPE_COUNT - 1U;
      if (type >= TOS_CONFIG_WIFI_DEAUTH_TYPE_COUNT)
        type = 0;
      s_wifi.deauth_type = (uint8_t)type;
      changed();
    } else if ((selected == CONNECTION_RADIO_NAME ||
                (selected == CONNECTION_RADIO_OPTION && is_wifi)) &&
               is_ok) {
      edit_text((connection_radio_row_t)selected);
    }
  }
  refresh(NULL);
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_connection_radio_close();
    s_screen = NULL;
  }
}
