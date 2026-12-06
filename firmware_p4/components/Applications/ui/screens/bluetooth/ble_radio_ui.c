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

#include "ble_radio_ui.h"
#include "ui_scroll.h"

#include <stdio.h>

#include "lvgl.h"
#include "esp_log.h"
#include "st7789.h"

#include "bluetooth_service.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "control_skin_ui.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_list.h"
#include "esp_attr.h"
#include "menu_component_ui.h"

static const char *TAG = "BLE_RADIO_UI";

#define RADIO_ICON "/assets/icons/bluetooth.bin"

#define BLE_ADDR_LEN 6

#define MX        10
#define CONTENT_W (ui_screen_w() - 2 * MX)
#define CARD_Y    50
#define CARD_H    58
#define ROWS_Y    118
#define ROW_H     42
#define ROW_GAP   8
#define ROW_STEP  (ROW_H + ROW_GAP)

#define COL_RAISE 0x170A28

enum {
  R_RANDOMIZE = 0,
  R_TXPOWER,
  R_DISCONNECT,
  R_COUNT,
};

typedef struct {
  const char *sym;
  const char *name;
} radio_row_def_t;

static const radio_row_def_t ROW_DEFS[R_COUNT] = {
    {LV_SYMBOL_REFRESH, "Randomize MAC"},
    {LV_SYMBOL_CHARGE, "Max TX Power"},
    {LV_SYMBOL_POWER, "Disconnect All"},
};

static lv_obj_t *s_screen = NULL;
static EXT_RAM_BSS_ATTR menu_component_t s_actions;
static lv_obj_t *s_card_mac = NULL;
static lv_obj_t *s_card_conn = NULL;
static lv_obj_t *s_row[R_COUNT];
static lv_obj_t *s_val_lbl[R_COUNT];

static char s_mac[18];
static int s_connected = 0;
static bool s_is_tx_maxed = false;
static int s_sel = 0;

static void radio_input(const input_event_t *ev, void *ctx);

static void read_mac(void) {
  uint8_t mac[BLE_ADDR_LEN] = {0};
  bluetooth_service_get_mac(mac);
  snprintf(s_mac,
           sizeof(s_mac),
           "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0],
           mac[1],
           mac[2],
           mac[3],
           mac[4],
           mac[5]);
}

static void update_card(void) {
  if (s_card_mac != NULL)
    lv_label_set_text_fmt(s_card_mac, "MAC: %s", s_mac);
  if (s_card_conn != NULL)
    lv_label_set_text_fmt(s_card_conn, "Connected: %d", s_connected);
}

static void update_values(void) {
  lv_label_set_text(s_val_lbl[R_TXPOWER], s_is_tx_maxed ? "MAX" : "");
  lv_label_set_text_fmt(s_val_lbl[R_DISCONNECT], "%d", s_connected);
  lv_label_set_text(s_val_lbl[R_RANDOMIZE], "");
}

static void refresh_selection(void) {
  for (int i = 0; i < R_COUNT; i++)
    ui_list_value_row_focus(s_row[i], i == s_sel);
  menu_component_scroll_to_item(&s_actions, s_row[s_sel]);
}

static lv_obj_t *radio_card(lv_obj_t *parent) {
  lv_obj_t *card = control_skin_card_create(parent, CONTENT_W, CARD_H);
  if (card == NULL)
    return NULL;
  lv_obj_align(card, LV_ALIGN_TOP_MID, 0, CARD_Y);
  lv_obj_set_style_pad_hor(card, 12, 0);
  lv_obj_set_style_pad_ver(card, 8, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(card, 4, 0);
  return card;
}

static lv_obj_t *make_row(lv_obj_t *parent, int i) {
  ui_list_value_row_t row = ui_list_value_row_create(
      parent, CONTENT_W - 14, ROW_H, ROW_DEFS[i].sym, ROW_DEFS[i].name, "");
  s_val_lbl[i] = row.value;
  if (row.root != NULL)
    lv_obj_align(row.root, LV_ALIGN_TOP_LEFT, 0, i * ROW_STEP);
  return row.root;
}

static void do_action(int idx) {
  switch (idx) {
    case R_RANDOMIZE:
      if (bluetooth_service_set_random_mac() == ESP_OK) {
        read_mac();
        update_card();
        ui_feedback(UI_FB_WRITE);
        notify(NOTIFY_INFO, "MAC randomized");
      } else {
        notify(NOTIFY_WARNING, "Radio not running");
      }
      break;
    case R_TXPOWER:
      if (bluetooth_service_set_max_power() == ESP_OK) {
        s_is_tx_maxed = true;
        update_values();
        ui_feedback(UI_FB_WRITE);
        notify(NOTIFY_SAVED, "TX power maxed");
      } else {
        notify(NOTIFY_WARNING, "Radio not running");
      }
      break;
    case R_DISCONNECT:
      bluetooth_service_disconnect_all();
      s_connected = bluetooth_service_get_connected_count();
      update_card();
      update_values();
      ui_feedback(UI_FB_WRITE);
      notify(NOTIFY_WARNING, "All devices dropped");
      break;
    default:
      break;
  }
  refresh_selection();
}

void ui_ble_radio_open(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_is_tx_maxed = false;
  s_sel = 0;
  read_mac();
  s_connected = bluetooth_service_get_connected_count();

  s_screen = ui_chrome_screen_create();

  ui_chrome_header(s_screen, "BLE RADIO", RADIO_ICON);
  ui_chrome_footer(s_screen, LV_SYMBOL_UP LV_SYMBOL_DOWN " Select  OK Run  BACK");

  lv_obj_t *card = radio_card(s_screen);
  if (card == NULL) {
    ESP_LOGE(TAG, "Cannot allocate Bluetooth card");
    notify(NOTIFY_WARNING, "Bluetooth screen unavailable");
    ui_switch_screen(SCREEN_BLE_MENU);
    return;
  }

  s_card_mac = lv_label_create(card);
  lv_obj_set_style_text_color(s_card_mac, current_theme.border_accent, 0);
  lv_obj_set_style_text_font(s_card_mac, &lv_font_montserrat_14, 0);

  s_card_conn = lv_label_create(card);
  lv_obj_set_style_text_color(s_card_conn, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_card_conn, &lv_font_montserrat_12, 0);

  lv_obj_t *list = lv_obj_create(s_screen);
  lv_obj_remove_style_all(list);
  lv_obj_set_size(list, CONTENT_W - 14, ui_screen_h() - ROWS_Y - UI_CHROME_FOOTER_H - 4);
  lv_obj_align(list, LV_ALIGN_TOP_LEFT, MX, ROWS_Y);
  ui_scroll_vertical(list);
  menu_component_attach_scroll(&s_actions, s_screen, list);
  for (int i = 0; i < R_COUNT; i++)
    s_row[i] = make_row(list, i);

  update_card();
  update_values();
  refresh_selection();

  ui_input_set_screen_handler(radio_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}

static void radio_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (ev->button) {
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_BLE_MENU);
      break;
    case INPUT_BTN_DOWN:
      if (nav) {
        s_sel = (s_sel + 1) % R_COUNT;
        refresh_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_UP:
      if (nav) {
        s_sel = (s_sel - 1 + R_COUNT) % R_COUNT;
        refresh_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_OK:
      if (press)
        do_action(s_sel);
      break;
    default:
      break;
  }
}
