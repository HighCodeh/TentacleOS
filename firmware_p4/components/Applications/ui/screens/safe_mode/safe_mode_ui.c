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

#include "safe_mode_ui.h"
#include "esp_attr.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

#include "lvgl.h"

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "boot_map_ui.h"
#include "boot_report.h"
#include "crash_report_ui.h"
#include "menu_component_ui.h"
#include "reboot_ui.h"
#include "sys_prio.h"
#include "tos_factory_reset.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_theme.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "notify_ui.h"

static const char *TAG = "SAFE_MODE_UI";

#define TITLE        "SAFE MODE"
#define TITLE_ICON   "/assets/icons/troubleshoot.bin"
#define MENU_HINT    "UP/DOWN  OK select  BACK"
#define CONFIRM_HINT "OK confirm   BACK cancel"

#define ROW_RESET_CONFIG 0
#define ROW_RESET_ALL    1
#define ROW_VIEW_CRASH   2
#define ROW_VIEW_BOOTMAP 3
#define ROW_REBOOT       4

#define FACTORY_TASK_STACK 8192
#define REBOOT_DELAY_MS    1200
#define MESSAGE_SIDE_PAD   16
#define MESSAGE_BORDER     2

typedef enum {
  SM_MENU,
  SM_CONFIRM_CONFIG,
  SM_CONFIRM_ALL,
  SM_WORKING,
  SM_ERROR,
} sm_state_t;

typedef enum {
  ACTION_RESET_CONFIG,
  ACTION_RESET_ALL,
} sm_action_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static sm_state_t s_state = SM_MENU;
static atomic_bool s_has_reset_error;

static void safe_mode_input(const input_event_t *ev, void *ctx);
static bool build_message(const char *title, const char *body, const char *hint, lv_color_t accent);

static void show_reset_error(void) {
  atomic_store(&s_has_reset_error, false);
  s_state = SM_ERROR;
  build_message("RESET FAILED",
                "Some data could not be cleared.\nCheck storage and retry.",
                "BACK return",
                lv_color_hex(UI_COL_DANGER));
}

static void factory_task(void *pv) {
  sm_action_t action = (sm_action_t)(intptr_t)pv;
  esp_err_t result =
      action == ACTION_RESET_ALL ? tos_factory_reset_all() : tos_factory_reset_config();
  if (result != ESP_OK) {
    ESP_LOGE(TAG, "Factory reset failed: %s", esp_err_to_name(result));
    atomic_store(&s_has_reset_error, true);
    if (ui_acquire()) {
      show_reset_error();
      ui_release();
    }
    vTaskDelete(NULL);
    return;
  }
  vTaskDelay(pdMS_TO_TICKS(REBOOT_DELAY_MS));
  esp_restart();
}

static void build_menu(void) {
  lv_obj_t *screen = ui_chrome_screen_create();
  if (screen == NULL) {
    s_state = SM_ERROR;
    ESP_LOGE(TAG, "Cannot allocate recovery menu");
    return;
  }
  lv_obj_t *previous = s_screen;
  s_screen = screen;
  s_state = SM_MENU;

  s_menu = menu_component_create(s_screen, TITLE, TITLE_ICON);
  menu_component_add_item(&s_menu, "/assets/icons/settings.bin", "Reset config");
  menu_component_add_item(&s_menu, "/assets/icons/warning.bin", "Reset all");
  menu_component_add_item(&s_menu, "/assets/icons/troubleshoot.bin", "View last crash");
  menu_component_add_item(&s_menu, "/assets/icons/storage.bin", "View boot map");
  menu_component_add_item(&s_menu, "/assets/icons/restart_alt.bin", "Reboot");

  // When we landed here from a boot loop, show the reset reason so the user sees
  // why the device came up degraded.
  if (boot_report_in_bootloop()) {
    static char loop_hint[64];
    snprintf(loop_hint,
             sizeof(loop_hint),
             "Boot loop: %s",
             boot_report_reason_str(boot_report_crash()->reason));
    menu_component_set_hint(&s_menu, loop_hint);
  } else {
    menu_component_set_hint(&s_menu, MENU_HINT);
  }

  ui_input_set_screen_handler(safe_mode_input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  if (previous != NULL)
    lv_obj_delete(previous);
}

static bool
build_message(const char *title, const char *body, const char *hint, lv_color_t accent) {
  lv_obj_t *screen = ui_chrome_screen_create();
  if (screen == NULL)
    goto cleanup;
  if (ui_chrome_header(screen, title, TITLE_ICON) == NULL)
    goto cleanup;
  if (hint != NULL && ui_chrome_footer(screen, hint) == NULL)
    goto cleanup;
  lv_obj_t *body_lbl = lv_label_create(screen);
  if (body_lbl == NULL)
    goto cleanup;
  lv_label_set_long_mode(body_lbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(body_lbl, ui_screen_w() - MESSAGE_SIDE_PAD * 2);
  lv_label_set_text(body_lbl, body);
  lv_obj_set_style_text_font(body_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(body_lbl, current_theme.text_main, 0);
  lv_obj_set_style_border_color(body_lbl, accent, 0);
  lv_obj_set_style_border_side(body_lbl, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(body_lbl, MESSAGE_BORDER, 0);
  lv_obj_set_style_pad_all(body_lbl, MESSAGE_SIDE_PAD, 0);
  lv_obj_set_style_text_align(body_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(body_lbl, LV_ALIGN_CENTER, 0, (UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H) / 2);

  lv_obj_t *previous = s_screen;
  s_screen = screen;
  ui_input_set_screen_handler(safe_mode_input, NULL);
  ui_screen_load_owned(&s_screen, screen);
  if (previous != NULL)
    lv_obj_delete(previous);
  return true;
cleanup:
  if (screen != NULL)
    lv_obj_delete(screen);
  s_state = SM_ERROR;
  ESP_LOGE(TAG, "Cannot allocate recovery message");
  notify(NOTIFY_WARNING, "Screen unavailable. BACK to retry");
  return false;
}

static void start_reset(sm_action_t action) {
  s_state = SM_WORKING;
  if (!build_message("ERASING",
                     action == ACTION_RESET_ALL
                         ? "Erasing all data.\nThe device will reboot."
                         : "Resetting configuration.\nThe device will reboot.",
                     NULL,
                     ui_theme_get_accent()))
    return;
  // Run the wipe off the LVGL task so file deletion never stalls the renderer.
  if (xTaskCreatePinnedToCore(factory_task,
                              "factory_reset",
                              FACTORY_TASK_STACK,
                              (void *)(intptr_t)action,
                              SYS_PRIO_SERVICE_HI,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create factory reset worker");
    show_reset_error();
  }
}

static void safe_mode_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  if (atomic_load(&s_has_reset_error))
    show_reset_error();
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (s_state) {
    case SM_MENU:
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
            ui_feedback(UI_FB_SELECT);
            if (sel == ROW_RESET_CONFIG) {
              s_state = SM_CONFIRM_CONFIG;
              build_message("RESET CONFIG",
                            "Restore all settings to factory defaults?\nUser data is kept.",
                            CONFIRM_HINT,
                            ui_theme_get_accent());
            } else if (sel == ROW_RESET_ALL) {
              s_state = SM_CONFIRM_ALL;
              build_message("RESET ALL",
                            "Erase config, all captures/loot and NVS?\nThis cannot be undone.",
                            CONFIRM_HINT,
                            lv_color_hex(UI_COL_DANGER));
            } else if (sel == ROW_VIEW_CRASH) {
              // Viewer returns to this menu via ui_safe_mode_open (rebuilds it).
              ui_crash_report_open_cb(ui_safe_mode_open);
            } else if (sel == ROW_VIEW_BOOTMAP) {
              ui_boot_map_open_cb(ui_safe_mode_open);
            } else if (sel == ROW_REBOOT) {
              reboot_ui_reboot();
            }
          }
          break;
        default:
          break;
      }
      break;

    case SM_CONFIRM_CONFIG:
      if (press && ev->button == INPUT_BTN_OK) {
        start_reset(ACTION_RESET_CONFIG);
      } else if (press && ev->button == INPUT_BTN_BACK) {
        build_menu();
      }
      break;

    case SM_CONFIRM_ALL:
      if (press && ev->button == INPUT_BTN_OK) {
        start_reset(ACTION_RESET_ALL);
      } else if (press && ev->button == INPUT_BTN_BACK) {
        build_menu();
      }
      break;

    case SM_ERROR:
      if (press && ev->button == INPUT_BTN_BACK)
        build_menu();
      break;

    case SM_WORKING:
      break; // ignore input while the wipe runs
  }
}

void ui_safe_mode_open(void) {
  ESP_LOGW(TAG, "Entering safe mode UI");
  build_menu();
}
