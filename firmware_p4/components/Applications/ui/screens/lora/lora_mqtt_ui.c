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

#include "esp_attr.h"
#include "ui_chrome.h"
#include "lora_mqtt_ui.h"

#include <string.h>
#include <stdio.h>

#include "esp_log.h"

#include "keyboard_ui.h"
#include "meshtastic_mqtt.h"
#include "menu_component_ui.h"
#include "notify_ui.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_semantic.h"
#include "ui_theme.h"

static const char *TAG = "LORA_MQTT";

#define FIELD_MAX          128
#define MQTT_UI_REFRESH_MS 500
#define PASS_MASK          "******"
#define PASS_UNSET         "(unset)"
#define HOST_DEFAULT       ""
#define USER_DEFAULT       ""

#define ICON_BROKER "/assets/icons/public.bin"
#define ICON_USER   "/assets/icons/hub.bin"
#define ICON_PASS   "/assets/icons/key.bin"
#define ICON_STATUS "/assets/icons/wifi_tethering.bin"
#define ICON_ACTION "/assets/icons/router.bin"
#define ICON_TITLE  "/assets/icons/lan.bin"

enum { ROW_BROKER = 0, ROW_USER, ROW_PASS, ROW_STATUS, ROW_ACTION, ROW_COUNT };

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static lv_timer_t *s_refresh;

static char s_broker[FIELD_MAX];
static char s_user[FIELD_MAX];
static char s_pass[FIELD_MAX];
static int s_edit_field = ROW_BROKER;

void ui_lora_mqtt_close(void) {
  if (s_refresh != NULL) {
    lv_timer_delete(s_refresh);
    s_refresh = NULL;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_lora_mqtt_close();
    s_screen = NULL;
  }
}

static void lora_mqtt_input(const input_event_t *ev, void *ctx);

static const char *pass_display(void) {
  return (s_pass[0] == '\0') ? PASS_UNSET : PASS_MASK;
}

static void store_field(char *dst, const char *text) {
  strncpy(dst, text, FIELD_MAX - 1);
  dst[FIELD_MAX - 1] = '\0';
}

static void on_kb_submit(const char *text, void *user_data) {
  (void)user_data;
  if (text == NULL || (text[0] == '\0' && s_edit_field == ROW_BROKER))
    return;

  if (s_edit_field == ROW_BROKER) {
    store_field(s_broker, text);
    menu_component_set_selector_value(&s_menu, ROW_BROKER, s_broker);
  } else if (s_edit_field == ROW_USER) {
    store_field(s_user, text);
    menu_component_set_selector_value(&s_menu, ROW_USER, s_user);
  } else if (s_edit_field == ROW_PASS) {
    store_field(s_pass, text);
    menu_component_set_selector_value(&s_menu, ROW_PASS, pass_display());
  }
  ui_feedback(UI_FB_WRITE);
}

static void refresh_status(void) {
  mt_mqtt_snapshot_t snapshot;
  meshtastic_mqtt_get_snapshot(&snapshot);
  const char *state = "Stopped";
  switch (snapshot.state) {
    case MT_MQTT_CONNECTING:
      state = "Connecting / subscribing";
      break;
    case MT_MQTT_LINKED:
      state = "Connected + subscribed";
      break;
    case MT_MQTT_STOPPING:
      state = "Disconnecting";
      break;
    case MT_MQTT_ERROR:
      state = esp_err_to_name(snapshot.error);
      break;
    default:
      break;
  }
  char status[96];
  snprintf(status,
           sizeof(status),
           "%s RX%lu TX%lu",
           state,
           (unsigned long)snapshot.received,
           (unsigned long)snapshot.published);
  menu_component_set_selector_value(&s_menu, ROW_STATUS, status);
  menu_component_set_selector_value(
      &s_menu, ROW_ACTION, snapshot.is_requested ? "Disconnect" : "Connect");
}

static void refresh_timer(lv_timer_t *timer) {
  (void)timer;
  if (lv_screen_active() == s_screen)
    refresh_status();
}

static void request_connect(void) {
  mt_mqtt_snapshot_t snapshot;
  meshtastic_mqtt_get_snapshot(&snapshot);
  if (snapshot.is_requested) {
    meshtastic_mqtt_stop();
  } else {
    esp_err_t error = meshtastic_mqtt_init(s_broker, s_user, s_pass);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "MQTT request rejected: %s", esp_err_to_name(error));
      notify(NOTIFY_WARNING,
             error == ESP_ERR_INVALID_STATE ? "Start Meshtastic first / wait for stop"
                                            : "Check MQTT broker and credentials");
    }
  }
  ui_feedback(UI_FB_SELECT);
  refresh_status();
}

static bool build_screen(void) {
  s_menu = menu_component_create(s_screen, "MQTT BRIDGE", ICON_TITLE);
  if (s_menu.items_cont == NULL)
    return false;
  menu_component_add_section(&s_menu, "BROKER");
  if (menu_component_add_selector(&s_menu, ICON_BROKER, "Broker", s_broker) == NULL)
    return false;
  if (menu_component_add_selector(&s_menu, ICON_USER, "User", s_user) == NULL)
    return false;
  if (menu_component_add_selector(&s_menu, ICON_PASS, "Pass", pass_display()) == NULL)
    return false;
  menu_component_add_section(&s_menu, "LINK");
  if (menu_component_add_selector(&s_menu, ICON_STATUS, "Status", "Stopped") == NULL)
    return false;
  if (menu_component_add_selector(&s_menu, ICON_ACTION, "Action", "Connect") == NULL)
    return false;
  menu_component_select(&s_menu, ROW_BROKER);
  menu_component_set_hint(&s_menu, LV_SYMBOL_UP LV_SYMBOL_DOWN "  move   OK edit/run   BACK exit");
  return true;
}

static void lora_mqtt_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav)
        menu_component_next(&s_menu);
      break;
    case INPUT_BTN_UP:
      if (nav)
        menu_component_prev(&s_menu);
      break;
    case INPUT_BTN_OK:
      if (press) {
        int sel = menu_component_get_selected(&s_menu);
        if (sel == ROW_BROKER || sel == ROW_USER || sel == ROW_PASS) {
          s_edit_field = sel;
          ui_feedback(UI_FB_SELECT);
          keyboard_open_config(
              &(keyboard_config_t){.title = sel == ROW_BROKER ? "MQTT broker"
                                            : sel == ROW_USER ? "MQTT username"
                                                              : "MQTT password",
                                   .initial = sel == ROW_BROKER ? s_broker
                                              : sel == ROW_USER ? s_user
                                                                : s_pass,
                                   .max_chars = FIELD_MAX - 1,
                                   .min_chars = sel == ROW_BROKER ? 1 : 0,
                                   .mode = sel == ROW_PASS ? KEYBOARD_PASSWORD : KEYBOARD_TEXT},
              on_kb_submit,
              NULL);
        } else if (sel == ROW_ACTION) {
          request_connect();
        }
      }
      break;
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_LORA_CHAT);
      break;
    default:
      break;
  }
}

void ui_lora_mqtt_open(void) {
  ui_theme_set_protocol(PROTOCOL_LORA);

  if (s_refresh != NULL) {
    lv_timer_del(s_refresh);
    s_refresh = NULL;
  }
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  if (s_broker[0] == '\0')
    store_field(s_broker, HOST_DEFAULT);
  if (s_user[0] == '\0')
    store_field(s_user, USER_DEFAULT);
  s_edit_field = ROW_BROKER;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL) {
    ESP_LOGE(TAG, "Cannot allocate LoRa screen");
    ui_lora_mqtt_close();
    ui_switch_screen(SCREEN_LORA_CHAT);
    return;
  }
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);

  if (!build_screen())
    goto cleanup;

  s_refresh = lv_timer_create(refresh_timer, MQTT_UI_REFRESH_MS, NULL);
  if (s_refresh == NULL)
    goto cleanup;
  ui_input_set_screen_handler(lora_mqtt_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);

  refresh_status();
  ESP_LOGI(TAG, "LoRa MQTT settings opened");
  return;
cleanup:
  ui_lora_mqtt_close();
  if (s_screen != NULL) {
    lv_obj_delete(s_screen);
    s_screen = NULL;
  }
  ESP_LOGE(TAG, "Cannot allocate MQTT controls");
  ui_switch_screen(SCREEN_LORA_CHAT);
  notify(NOTIFY_WARNING, "MQTT screen unavailable");
}
