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

#include "hid_menu_ui.h"

#include "esp_attr.h"
#include "esp_log.h"
#include "lvgl.h"

#include "led_control.h"
#include "menu_component_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_theme.h"

#define HID_ICON "/assets/icons/usb.bin"

static const char *TAG = "HID_MENU_UI";
static lv_obj_t *s_screen;
static EXT_RAM_BSS_ATTR menu_component_t s_menu;
static bool s_is_ready;

static void input(const input_event_t *event, void *context);
static void open_badusb(lv_event_t *event);
static void open_authentication(lv_event_t *event);

void hid_menu_ui_open(void) {
  s_is_ready = false;
  ui_input_set_screen_handler(input, NULL);
  lv_obj_t *root = ui_chrome_screen_create();
  if (root == NULL)
    goto cleanup;
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_screen = root;
  s_menu = menu_component_create(root, "HID", HID_ICON);
  if (s_menu.screen == NULL)
    goto cleanup;
  lv_obj_t *row = menu_component_add_item(&s_menu, HID_ICON, "BadUSB");
  if (row == NULL || lv_obj_add_event_cb(row, open_badusb, LV_EVENT_SHORT_CLICKED, root) == NULL)
    goto cleanup;
  row = menu_component_add_item(&s_menu, HID_ICON, "Authentication");
  if (row == NULL ||
      lv_obj_add_event_cb(row, open_authentication, LV_EVENT_SHORT_CLICKED, root) == NULL)
    goto cleanup;
  menu_component_set_hint(&s_menu, "OK Open   BACK");
  menu_component_select(&s_menu, 0);
  s_is_ready = true;
  ui_screen_load_owned(&s_screen, root);
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate HID menu");
  led_signal_error();
  if (root != NULL) {
    lv_obj_clean(root);
    lv_obj_t *label = lv_label_create(root);
    if (label != NULL) {
      lv_label_set_text(label, "Unable to open HID\nBACK to menu");
      lv_obj_set_style_text_color(label, current_theme.text_main, 0);
      lv_obj_center(label);
    }
    ui_screen_load_owned(&s_screen, root);
  }
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (event == NULL || event->action != INPUT_ACTION_PRESS ||
      ui_current_screen() != SCREEN_HID_MENU)
    return;
  if (event->button == INPUT_BTN_BACK) {
    ui_feedback(UI_FB_NAV);
    ui_switch_screen(SCREEN_MENU);
  } else if (s_is_ready && event->button == INPUT_BTN_UP) {
    menu_component_prev(&s_menu);
  } else if (s_is_ready && event->button == INPUT_BTN_DOWN) {
    menu_component_next(&s_menu);
  } else if (event->button == INPUT_BTN_OK && s_is_ready && s_screen == lv_screen_active()) {
    ui_feedback(UI_FB_SELECT);
    ui_switch_screen(menu_component_get_selected(&s_menu) == 0 ? SCREEN_BADUSB_MENU
                                                               : SCREEN_AUTHENTICATION);
  }
}

static void open_badusb(lv_event_t *event) {
  if (s_is_ready && lv_event_get_user_data(event) == s_screen && s_screen == lv_screen_active() &&
      ui_current_screen() == SCREEN_HID_MENU) {
    ui_feedback(UI_FB_SELECT);
    ui_switch_screen(SCREEN_BADUSB_MENU);
  }
}

static void open_authentication(lv_event_t *event) {
  if (s_is_ready && lv_event_get_user_data(event) == s_screen && s_screen == lv_screen_active() &&
      ui_current_screen() == SCREEN_HID_MENU) {
    ui_feedback(UI_FB_SELECT);
    ui_switch_screen(SCREEN_AUTHENTICATION);
  }
}
