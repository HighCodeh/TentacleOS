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

#include "ir_saved_ui.h"

#include "esp_attr.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"
#include "st7789.h"

#include "assets_manager.h"
#include "capture_result_ui.h"
#include "ir_store.h"
#include "keyboard_ui.h"
#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"

static const char *TAG = "IR_SAVED_UI";

#define MAX_FILES       IR_STORE_MAX_ENTRIES
#define SEND_STATUS_LEN (IR_STORE_NAME_MAX + 24)

#define IR_ICON        "/assets/icons/settings_input_antenna.bin"
#define IR_SIGNAL_ICON "/assets/icons/settings_remote.bin"

typedef enum {
  LEVEL_FILES = 0,
  LEVEL_ACTIONS,
} browse_level_t;

static lv_obj_t *s_screen = NULL;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
static capture_result_t s_cr = {0};

static browse_level_t s_level = LEVEL_FILES;
static int s_file = 0;

EXT_RAM_BSS_ATTR static ir_store_entry_t s_files[MAX_FILES];
static int s_file_count = 0;

static lv_obj_t *s_file_list = NULL;
static lv_obj_t *s_file_rows[MAX_FILES];

static void build_screen(void);
static void ir_saved_input(const input_event_t *ev, void *ctx);

static void reload_all(void) {
  s_file_count = ir_store_list(s_files, MAX_FILES);
  if (s_file_count < 0)
    s_file_count = 0;
  if (s_file >= s_file_count)
    s_file = s_file_count > 0 ? s_file_count - 1 : 0;
}

static void selected_value(char *buf, size_t cap) {
  buf[0] = '\0';
  ir_file_t f;
  ir_file_init(&f);
  if (ir_store_load(s_files[s_file].path, &f) == ESP_OK && f.count > 0) {
    ir_signal_t *s = &f.signals[0];
    if (!s->is_raw && s->data.protocol != IR_PROTO_UNKNOWN)
      snprintf(buf,
               cap,
               "cmd 0x%02lX / 0x%02lX",
               (unsigned long)s->data.address,
               (unsigned long)s->data.command);
    else
      snprintf(buf, cap, "raw signal");
  } else {
    snprintf(buf, cap, "--");
  }
  ir_file_free(&f);
}

static void send_selected(void) {
  ir_file_t file;
  ir_file_init(&file);
  esp_err_t err = ir_store_load(s_files[s_file].path, &file);
  if (err == ESP_OK)
    err = file.count > 0 ? ir_store_send_signal(&file.signals[0]) : ESP_ERR_NOT_FOUND;
  ir_file_free(&file);
  char message[SEND_STATUS_LEN];
  if (err == ESP_OK) {
    snprintf(message, sizeof(message), "Sent: %s", s_files[s_file].name);
    notify(NOTIFY_INFO, message);
  } else {
    ESP_LOGW(TAG, "Send failed for %s: %s", s_files[s_file].name, esp_err_to_name(err));
    notify(NOTIFY_WARNING, "Send failed; check signal file");
  }
}

static void rebuild_async(void *p) {
  (void)p;
  build_screen();
}

static void on_rename_submit(const char *text, void *ud) {
  (void)ud;
  if (text == NULL || text[0] == '\0')
    return;
  if (strcmp(s_files[s_file].name, text) != 0 && ir_store_exists(text)) {
    notify(NOTIFY_WARNING, "Name exists; choose another");
    keyboard_open_filename("Rename IR signal", text, IR_STORE_NAME_MAX - 1, on_rename_submit);
    return;
  }
  if (strcmp(s_files[s_file].name, text) == 0 ||
      ir_store_rename(s_files[s_file].name, text) == ESP_OK) {
    ui_feedback(UI_FB_WRITE);
    notify(NOTIFY_INFO, "Signal renamed");
  } else {
    notify(NOTIFY_WARNING, "Rename failed");
  }
  reload_all();
  for (int i = 0; i < s_file_count; i++) {
    if (strcmp(s_files[i].name, text) == 0) {
      s_file = i;
      break;
    }
  }
  if (s_file_count == 0)
    s_level = LEVEL_FILES;
  ui_async_call(rebuild_async, NULL);
}

static void on_delete_confirm(bool confirm) {
  if (!confirm)
    return;
  if (ir_store_delete(s_files[s_file].name) != ESP_OK) {
    notify(NOTIFY_WARNING, "Delete failed; signal retained");
    return;
  }
  ui_feedback(UI_FB_WRITE);
  notify(NOTIFY_INFO, "Signal deleted");
  reload_all();
  s_level = LEVEL_FILES;
  ui_async_call(rebuild_async, NULL);
}

static void style_file_row(int i, bool is_selected) {
  ui_list_row_focus(s_file_rows[i], is_selected);
}

static void update_file_selection(void) {
  for (int i = 0; i < s_file_count; i++)
    style_file_row(i, i == s_file);
  if (s_file_list != NULL && s_file >= 0 && s_file < s_file_count && s_file_rows[s_file] != NULL) {
    lv_obj_update_layout(s_file_list);
    ui_scroll_reveal(s_file_rows[s_file]);
  }
}

static void build_files_list(void) {
  if (s_file >= s_file_count)
    s_file = s_file_count - 1;
  if (s_file < 0)
    s_file = 0;

  ui_chrome_header(s_screen, "SAVED SIGNALS", IR_ICON);

  lv_obj_t *cont = ui_list_create(s_screen);
  s_file_list = cont;
  for (int i = 0; i < s_file_count; ++i) {
    ui_list_entry_t entry = {
        .title = s_files[i].name, .detail = s_files[i].proto, .icon = FILE_ICON_IR};
    ui_list_row_t row = ui_list_row_create(cont, &entry);
    s_file_rows[i] = row.root;
  }
  update_file_selection();

  ui_chrome_footer(s_screen, "OK Open   BACK Back");
}

static void build_screen(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_file_list = NULL;
  s_cr = (capture_result_t){0};

  s_screen = ui_chrome_screen_create();

  if (s_file_count == 0) {
    s_level = LEVEL_FILES;
    s_menu = menu_component_create(s_screen, "SAVED SIGNALS", IR_ICON);
    menu_component_add_item(&s_menu, IR_SIGNAL_ICON, "No saved signals");
    menu_component_set_hint(&s_menu, "Learn a signal first   BACK Exit");
  } else if (s_level == LEVEL_FILES) {
    build_files_list();
  } else {
    char value[32];
    selected_value(value, sizeof(value));
    ui_chrome_header(s_screen, s_files[s_file].name, IR_ICON);
    capture_result_cfg_t cfg = {
        .accent = current_theme.border_accent,
        .card_icon = IR_ICON,
        .card_title = s_files[s_file].name,
        .card_sub = s_files[s_file].proto,
        .card_value = value,
        .primary_label = "Send",
        .again_label = "Rename",
    };
    const capture_result_action_cfg_t actions[] = {
        {.id = CAP_ACT_PRIMARY, .symbol = LV_SYMBOL_UPLOAD, .label = "Send"},
        {.id = CAP_ACT_AGAIN, .symbol = LV_SYMBOL_EDIT, .label = "Rename"},
        {.id = CAP_ACT_DISCARD, .symbol = LV_SYMBOL_TRASH, .label = "Delete"},
    };
    s_cr =
        capture_result_create_custom(s_screen, &cfg, actions, sizeof(actions) / sizeof(actions[0]));
    ui_chrome_footer(s_screen, "UP/DOWN choose   OK do   BACK back");
  }

  ui_input_set_screen_handler(ir_saved_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
}

static void ir_saved_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if (s_level == LEVEL_ACTIONS) {
    switch (ev->button) {
      case INPUT_BTN_DOWN:
        if (nav) {
          capture_result_next(&s_cr);
          ui_feedback(UI_FB_NAV);
        }
        break;
      case INPUT_BTN_UP:
        if (nav) {
          capture_result_prev(&s_cr);
          ui_feedback(UI_FB_NAV);
        }
        break;
      case INPUT_BTN_OK:
        if (press) {
          switch (capture_result_selected(&s_cr)) {
            case CAP_ACT_PRIMARY:
              ui_feedback(UI_FB_EMULATE);
              send_selected();
              break;
            case CAP_ACT_AGAIN:
              keyboard_open_filename("Rename IR signal",
                                     s_files[s_file].name,
                                     IR_STORE_NAME_MAX - 1,
                                     on_rename_submit);
              break;
            case CAP_ACT_DISCARD:
              msgbox_open(
                  LV_SYMBOL_TRASH, "Delete this signal?", "Delete", "Cancel", on_delete_confirm);
              break;
            default:
              break;
          }
        }
        break;
      case INPUT_BTN_BACK:
        if (press) {
          s_level = LEVEL_FILES;
          build_screen();
        }
        break;
      default:
        break;
    }
    return;
  }

  switch (ev->button) {
    case INPUT_BTN_DOWN:
      if (nav && s_file < s_file_count - 1) {
        s_file++;
        update_file_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_UP:
      if (nav && s_file > 0) {
        s_file--;
        update_file_selection();
        ui_feedback(UI_FB_NAV);
      }
      break;
    case INPUT_BTN_OK:
      if (press && s_file_count > 0) {
        s_level = LEVEL_ACTIONS;
        ui_feedback(UI_FB_SELECT);
        build_screen();
      }
      break;
    case INPUT_BTN_BACK:
      if (press)
        ui_switch_screen(SCREEN_IR_MENU);
      break;
    default:
      break;
  }
}

void ui_ir_saved_open(void) {
  s_level = LEVEL_FILES;
  s_file = 0;
  reload_all();
  build_screen();
}
