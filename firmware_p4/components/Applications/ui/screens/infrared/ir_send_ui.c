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

#include "ir_send_ui.h"

#include "esp_attr.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

#include "ui_list.h"
#include "capture_result_ui.h"
#include "ir_store.h"
#include "ui_scroll.h"
#include "notify_ui.h"
#include "sigwave_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_semantic.h"
#include "ui_theme.h"

static const char *TAG = "IR_SEND_UI";

#define IR_ICON "/assets/icons/podcasts.bin"

#define FILE_ROWS 3

#define TICK_MS      50
#define SENDING_MS   1600
#define DOT_CYCLE_MS 350
#define REVEAL_MS    2600

#define CONTENT_MARGIN 12
#define STATUS_Y       (UI_CHROME_HEADER_H + 8)
#define CARD_Y         (STATUS_Y + 26)
#define CARD_W         (ui_screen_w() - CONTENT_MARGIN * 2)
#define SIG_Y          (CARD_Y + UI_LIST_ROW_HEIGHT + 12)

#define STATUS_SENDING "Sending"
#define STATUS_SENT    "Signal sent!"

#define HINT_SENDING "Transmitting..."
#define HINT_SENT    "BACK = Exit"
#define HINT_OPTIONS "UP/DOWN choose   OK do   BACK exit"

#define EMPTY_NAME "No signals - use Learn"

typedef enum {
  VIEW_LIST = 0,
  VIEW_SENDING,
  VIEW_SENT,
} send_view_t;

static lv_obj_t *s_screen = NULL;
static lv_obj_t *s_list;
static ui_list_row_t s_rows[FILE_ROWS];
static ui_list_window_t s_window;
static send_view_t s_view = VIEW_LIST;
static int s_sel = 0;

EXT_RAM_BSS_ATTR static ir_store_entry_t s_entries[IR_STORE_MAX_ENTRIES];
static int s_count = 0;

static lv_timer_t *s_tick_timer = NULL;
static lv_timer_t *s_send_timer = NULL;

static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_hint_label = NULL;
static lv_obj_t *s_card = NULL;
static lv_obj_t *s_sig = NULL;
static capture_result_t s_cr = {0};
static bool s_options = false;
static uint32_t s_send_start = 0;
static uint32_t s_sent_at = 0;

static void ir_send_tick_cb(lv_timer_t *t);
static void ir_send_input(const input_event_t *ev, void *ctx);
static bool build_list(void);
static bool build_sending(void);
static void send_done_cb(lv_timer_t *t);

static const char *sel_name(void) {
  return (s_count > 0 && s_sel >= 0 && s_sel < s_count) ? s_entries[s_sel].name : EMPTY_NAME;
}

static const char *sel_proto(void) {
  return (s_count > 0 && s_sel >= 0 && s_sel < s_count) ? s_entries[s_sel].proto : "IR";
}

static void stop_send_timer(void) {
  if (s_send_timer != NULL) {
    lv_timer_delete(s_send_timer);
    s_send_timer = NULL;
  }
}

void ui_ir_send_close(void) {
  stop_send_timer();
  if (s_tick_timer != NULL) {
    lv_timer_delete(s_tick_timer);
    s_tick_timer = NULL;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_ir_send_close();
    s_screen = NULL;
    s_list = NULL;
    s_status_label = NULL;
    s_hint_label = NULL;
    s_card = NULL;
    s_sig = NULL;
    s_cr = (capture_result_t){0};
    s_window = (ui_list_window_t){0};
    for (int index = 0; index < FILE_ROWS; ++index)
      s_rows[index] = (ui_list_row_t){0};
  }
}

static void refresh_list(void) {
  int first = s_sel > 0 ? s_sel - 1 : 0;
  int maximum_first = s_count > FILE_ROWS ? s_count - FILE_ROWS : 0;
  if (first > maximum_first)
    first = maximum_first;
  int visible = s_count - first;
  if (visible > FILE_ROWS)
    visible = FILE_ROWS;
  for (int row = 0; row < FILE_ROWS; ++row) {
    if (row >= visible) {
      lv_obj_add_flag(s_rows[row].root, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    int index = first + row;
    lv_obj_remove_flag(s_rows[row].root, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_rows[row].title, s_entries[index].name);
    lv_label_set_text(s_rows[row].detail, s_entries[index].proto);
    ui_list_row_focus(s_rows[row].root, index == s_sel);
  }
  ui_list_window_set(&s_window, s_count, first, visible);
  if (visible > 0)
    ui_scroll_reveal(s_rows[s_sel - first].root);
}

static void allocation_failed(void) {
  ESP_LOGE(TAG, "Cannot allocate IR screen");
  ui_ir_send_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  ui_switch_screen(SCREEN_IR_MENU);
  notify(NOTIFY_WARNING, "IR screen unavailable");
}

static void set_status(const char *text, bool success) {
  if (s_status_label == NULL)
    return;
  lv_label_set_text(s_status_label, text);
  lv_obj_set_style_text_color(
      s_status_label, success ? lv_color_hex(UI_COL_SUCCESS) : current_theme.text_main, 0);
}

static void set_hint(const char *text) {
  if (s_hint_label != NULL)
    ui_chrome_footer_set_text(s_hint_label, text);
}

static lv_obj_t *build_cartridge(lv_obj_t *parent) {
  ui_list_entry_t entry = {.title = sel_name(), .detail = sel_proto(), .icon = FILE_ICON_IR};
  ui_list_row_t row = ui_list_row_create(parent, &entry);
  if (row.root != NULL) {
    lv_obj_set_width(row.root, CARD_W);
    lv_obj_align(row.root, LV_ALIGN_TOP_MID, 0, CARD_Y);
  }
  return row.root;
}

static bool build_list(void) {
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  s_options = false;
  s_count = ir_store_list(s_entries, IR_STORE_MAX_ENTRIES);
  if (s_count < 0)
    s_count = 0;
  if (s_sel >= s_count)
    s_sel = s_count > 0 ? s_count - 1 : 0;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "IR SEND", IR_ICON);
  ui_chrome_footer(s_screen, "UP/DOWN choose   OK send   BACK exit");
  s_list = ui_list_create(s_screen);
  if (s_list == NULL)
    goto cleanup;
  s_window = ui_list_window_create(s_list);
  if (s_window.before == NULL || s_window.after == NULL)
    goto cleanup;
  for (int index = 0; index < FILE_ROWS; ++index) {
    ui_list_entry_t entry = {.title = "", .detail = "", .icon = FILE_ICON_IR};
    s_rows[index] = ui_list_row_create(s_list, &entry);
    if (s_rows[index].root == NULL)
      goto cleanup;
  }
  refresh_list();
  if (s_count == 0) {
    lv_obj_t *empty = lv_label_create(s_list);
    if (empty == NULL)
      goto cleanup;
    lv_obj_set_width(empty, LV_PCT(100));
    lv_label_set_text(empty, EMPTY_NAME);
    lv_obj_set_style_text_color(empty, current_theme.text_main, 0);
  }
  ui_screen_load_owned(&s_screen, s_screen);
  return true;

cleanup:
  allocation_failed();
  return false;
}

static bool build_sending(void) {
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_cr = (capture_result_t){0};
  s_options = false;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "Send", IR_ICON);

  s_status_label = lv_label_create(s_screen);
  if (s_status_label == NULL)
    goto cleanup;
  lv_label_set_text(s_status_label, STATUS_SENDING);
  lv_obj_set_style_text_color(s_status_label, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_status_label, LV_ALIGN_TOP_MID, 0, STATUS_Y);

  s_card = build_cartridge(s_screen);
  if (s_card == NULL)
    goto cleanup;
  s_sig = sigwave_create(s_screen, LV_ALIGN_TOP_MID, 0, SIG_Y);
  if (s_sig == NULL)
    goto cleanup;

  s_hint_label = ui_chrome_footer(s_screen, HINT_SENDING);

  s_tick_timer = lv_timer_create(ir_send_tick_cb, TICK_MS, NULL);
  if (s_tick_timer == NULL)
    goto cleanup;
  ui_screen_load_owned(&s_screen, s_screen);
  return true;

cleanup:
  allocation_failed();
  return false;
}

static void show_options(void) {
  if (s_card != NULL) {
    lv_obj_del(s_card);
    s_card = NULL;
  }
  if (s_sig != NULL) {
    lv_obj_del(s_sig);
    s_sig = NULL;
  }
  if (s_status_label != NULL) {
    lv_obj_add_flag(s_status_label, LV_OBJ_FLAG_HIDDEN);
  }

  capture_result_cfg_t cfg = {
      .accent = current_theme.border_accent,
      .card_icon = IR_ICON,
      .card_title = sel_name(),
      .card_sub = sel_proto(),
      .card_value = "sent",
      .primary_label = "Send again",
      .again_label = "Pick another",
  };
  s_cr = capture_result_create(s_screen, &cfg);
  s_options = true;
  set_hint(HINT_OPTIONS);
}

// Actually transmit the selected file's first signal. Quick and blocking; the
// on-screen "Sending" animation continues cosmetically.
static void transmit_selected(void) {
  if (s_count <= 0 || s_sel < 0 || s_sel >= s_count)
    return;
  ir_file_t f;
  ir_file_init(&f);
  esp_err_t r = ESP_FAIL;
  if (ir_store_load(s_entries[s_sel].path, &f) == ESP_OK && f.count > 0)
    r = ir_store_send_signal(&f.signals[0]);
  else
    ESP_LOGW(TAG, "load %s failed", s_entries[s_sel].path);
  ir_file_free(&f);
  if (r != ESP_OK)
    notify(NOTIFY_WARNING, "Send failed");
}

static void start_send(void) {
  stop_send_timer();
  s_view = VIEW_SENDING;
  s_send_start = lv_tick_get();
  if (!build_sending())
    return;
  s_send_timer = lv_timer_create(send_done_cb, SENDING_MS, NULL);
  if (s_send_timer == NULL) {
    ESP_LOGE(TAG, "Cannot allocate IR send feedback timer");
    ui_switch_screen(SCREEN_IR_MENU);
    notify(NOTIFY_WARNING, "IR sending screen unavailable");
    return;
  }
  lv_timer_set_repeat_count(s_send_timer, 1);
  transmit_selected();
  ui_feedback(UI_FB_SELECT);
}

static void send_done_cb(lv_timer_t *t) {
  (void)t;
  s_send_timer = NULL;
  if (lv_screen_active() != s_screen)
    return;

  s_view = VIEW_SENT;
  s_options = false;
  set_status(STATUS_SENT, true);

  if (s_sig != NULL) {
    lv_obj_del(s_sig);
    s_sig = NULL;
  }
  s_sig = sigwave_create_static(s_screen, LV_ALIGN_TOP_MID, 0, SIG_Y);

  if (s_card != NULL) {
    lv_obj_fade_in(s_card, UI_CONTENT_FADE_MS, 0);
  }

  s_sent_at = lv_tick_get();
  set_hint(HINT_SENT);
  ui_feedback(UI_FB_WRITE);
}

static void sending_tick(void) {
  if (s_status_label == NULL)
    return;
  int dots = ((lv_tick_get() - s_send_start) / DOT_CYCLE_MS) % 4;
  char buf[24];
  snprintf(buf,
           sizeof(buf),
           "%s%s",
           STATUS_SENDING,
           dots == 1   ? "."
           : dots == 2 ? ".."
           : dots == 3 ? "..."
                       : "");
  lv_label_set_text(s_status_label, buf);
}

static void ir_send_tick_cb(lv_timer_t *t) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(t);
    s_tick_timer = NULL;
    return;
  }

  if (s_view == VIEW_SENDING) {
    sending_tick();
  } else if (s_view == VIEW_SENT && !s_options && lv_tick_get() - s_sent_at >= REVEAL_MS) {
    show_options();
  }
}

static void ir_send_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  switch (s_view) {
    case VIEW_LIST:
      switch (ev->button) {
        case INPUT_BTN_DOWN:
          if (nav) {
            if (s_count > 0) {
              s_sel = (s_sel + 1) % s_count;
              refresh_list();
            }
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_UP:
          if (nav) {
            if (s_count > 0) {
              s_sel = (s_sel + s_count - 1) % s_count;
              refresh_list();
            }
            ui_feedback(UI_FB_NAV);
          }
          break;
        case INPUT_BTN_OK:
        case INPUT_BTN_RIGHT:
          if (press) {
            if (s_count <= 0) {
              notify(NOTIFY_INFO, "Capture a signal in Learn first");
            } else {
              start_send();
            }
          }
          break;
        case INPUT_BTN_BACK:
          if (press)
            ui_switch_screen(SCREEN_IR_MENU);
          break;
        default:
          break;
      }
      break;

    case VIEW_SENDING:
      if (ev->button == INPUT_BTN_BACK && press) {
        stop_send_timer();
        s_view = VIEW_LIST;
        build_list();
      }
      break;

    case VIEW_SENT:
      if (!s_options) {
        if (ev->button == INPUT_BTN_BACK && press) {
          s_view = VIEW_LIST;
          build_list();
        }
      } else {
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
                  start_send();
                  break;
                case CAP_ACT_SAVE:
                  capture_result_mark_saved(&s_cr);
                  notify(NOTIFY_INFO, "Already saved");
                  break;
                case CAP_ACT_AGAIN:
                  s_view = VIEW_LIST;
                  build_list();
                  break;
                case CAP_ACT_DISCARD:
                  ui_switch_screen(SCREEN_IR_MENU);
                  break;
                default:
                  break;
              }
            }
            break;
          case INPUT_BTN_BACK:
            if (press) {
              s_view = VIEW_LIST;
              build_list();
            }
            break;
          default:
            break;
        }
      }
      break;

    default:
      break;
  }
}

void ui_ir_send_open(void) {
  ui_ir_send_close();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_status_label = NULL;
  s_hint_label = NULL;
  s_card = NULL;
  s_sig = NULL;
  s_cr = (capture_result_t){0};
  s_options = false;
  s_view = VIEW_LIST;
  s_sel = 0;

  if (build_list())
    ui_input_set_screen_handler(ir_send_input, NULL);
}
