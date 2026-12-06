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

#include "ir_receive_ui.h"
#include "esp_attr.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

#include "capture_result_ui.h"
#include "ui_list.h"
#include "ui_metrics.h"
#include "ir.h"
#include "ir_ac.h"
#include "ir_store.h"
#include "keyboard_ui.h"
#include "notify_ui.h"
#include "sigwave_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_semantic.h"
#include "ui_theme.h"
#include "waves_ui.h"

static const char *TAG = "IR_RX_UI";

#define CONTENT_MARGIN 12
#define STATUS_Y       (UI_CHROME_HEADER_H + 6)
#define DETAIL_Y       (STATUS_Y + 18)
#define CARD_Y         (DETAIL_Y + 24)
#define WAVES_Y        (DETAIL_Y + 18)
#define SIGNAL_HEIGHT  40
#define SIGNAL_GAP     4
#define WAVES_MAX_SIZE 140
#define SIGNAL_BOTTOM  (UI_CHROME_FOOTER_H + SIGNAL_GAP)
#define CONTENT_WIDTH  (ui_screen_w() - CONTENT_MARGIN * 2)

#define POLL_TICK_MS      50
#define CAPTURE_WINDOW_MS 1500 // one ir_capture_start() window; re-armed while listening
#define DOT_CYCLE_MS      350

#define IR_ICON "/assets/icons/settings_input_antenna.bin"

#define STATUS_IDLE     "Press OK to start"
#define STATUS_BUSY     "Waiting for signal"
#define STATUS_CAPTURED "Signal captured!"
#define STATUS_SAVED    "Signal saved!"

#define DETAIL_AIM "Point remote at device"

#define HINT_IDLE     "OK = Capture   BACK = Exit"
#define HINT_BUSY     "BACK to cancel"
#define HINT_SHOW     "BACK = Exit"
#define HINT_CAPTURED "UP/DOWN choose   OK do   BACK exit"

#define REVEAL_MS 3000

#define WAVES_IDLE_OPA LV_OPA_40

typedef enum {
  ST_IDLE = 0,
  ST_CAPTURING,
  ST_CAPTURED,
  ST_OPTIONS,
} rx_state_t;

static lv_obj_t *s_screen = NULL;
static lv_timer_t *s_tick_timer = NULL;
static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_detail_label = NULL;
static lv_obj_t *s_hint_label = NULL;
static lv_obj_t *s_waves = NULL;
static lv_obj_t *s_sig = NULL;
static lv_obj_t *s_card = NULL;
static capture_result_t s_cr = {0};
static rx_state_t s_state = ST_IDLE;
static uint32_t s_capture_start = 0;
static uint32_t s_captured_at = 0;
static bool s_saved = false;
static bool s_listening = false;
static ir_data_t s_captured = {0};
static ir_ac_state_t s_ac = {0};
static bool s_is_ac = false;
static char s_card_text[48];
EXT_RAM_BSS_ATTR static rmt_symbol_word_t s_raw_buf[IR_MAX_SYMBOLS];

static void ir_receive_tick_cb(lv_timer_t *timer);
static void ir_receive_input(const input_event_t *ev, void *ctx);
static void build_captured_card(void);

static void clear_result(void) {
  if (s_card != NULL) {
    lv_obj_del(s_card);
    s_card = NULL;
  }
  capture_result_destroy(&s_cr);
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

static void stop_listening(void) {
  s_listening = false;
  ir_capture_reset();
}

void ui_ir_receive_close(void) {
  if (s_tick_timer != NULL) {
    lv_timer_delete(s_tick_timer);
    s_tick_timer = NULL;
  }
  stop_listening();
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_ir_receive_close();
    s_screen = NULL;
    s_status_label = NULL;
    s_detail_label = NULL;
    s_hint_label = NULL;
    s_waves = NULL;
    s_sig = NULL;
    s_card = NULL;
    s_cr = (capture_result_t){0};
  }
}

static void start_capture(void) {
  clear_result();
  s_state = ST_CAPTURING;
  s_saved = false;
  s_capture_start = lv_tick_get();
  if (s_status_label)
    lv_obj_remove_flag(s_status_label, LV_OBJ_FLAG_HIDDEN);
  if (s_detail_label)
    lv_obj_remove_flag(s_detail_label, LV_OBJ_FLAG_HIDDEN);
  set_status(STATUS_BUSY, false);
  if (s_detail_label)
    lv_label_set_text(s_detail_label, DETAIL_AIM);
  if (s_waves) {
    lv_obj_remove_flag(s_waves, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(s_waves, LV_OPA_COVER, 0);
  }
  if (s_sig)
    lv_obj_remove_flag(s_sig, LV_OBJ_FLAG_HIDDEN);
  set_hint(HINT_BUSY);

  ir_capture_reset();
  ir_capture_start(CAPTURE_WINDOW_MS);
  s_listening = true;
}

// Populate the captured card from the real decoded frame in s_captured.
static void build_captured_card(void) {
  s_state = ST_CAPTURED;
  s_listening = false;
  if (s_waves)
    lv_obj_add_flag(s_waves, LV_OBJ_FLAG_HIDDEN);
  if (s_sig)
    lv_obj_add_flag(s_sig, LV_OBJ_FLAG_HIDDEN);
  set_status(STATUS_CAPTURED, true);
  if (s_detail_label)
    lv_label_set_text(s_detail_label, "");

  const char *protocol =
      s_is_ac ? ir_ac_protocol_name(s_ac.protocol) : ir_protocol_name(s_captured.protocol);
  if (s_is_ac) {
    snprintf(s_card_text,
             sizeof(s_card_text),
             "%s %dC / %s / %s",
             ir_ac_mode_name(s_ac.mode),
             (int)s_ac.temp_c,
             ir_ac_fan_name(s_ac.fan),
             s_ac.power ? "ON" : "OFF");
  } else if (s_captured.protocol != IR_PROTO_UNKNOWN) {
    snprintf(s_card_text,
             sizeof(s_card_text),
             "0x%02lX / 0x%02lX",
             (unsigned long)s_captured.address,
             (unsigned long)s_captured.command);
  } else {
    protocol = "RAW signal";
    snprintf(s_card_text, sizeof(s_card_text), "Undecoded capture");
  }
  ui_list_entry_t entry = {.title = protocol, .detail = s_card_text, .icon = FILE_ICON_IR};
  ui_list_row_t row = ui_list_row_create(s_screen, &entry);
  s_card = row.root;
  if (s_card != NULL) {
    lv_obj_set_width(s_card, CONTENT_WIDTH);
    lv_obj_align(s_card, LV_ALIGN_TOP_MID, 0, CARD_Y);
  } else {
    ESP_LOGE(TAG, "Cannot allocate IR capture card");
    notify(NOTIFY_WARNING, "Capture preview unavailable");
  }

  s_captured_at = lv_tick_get();
  set_hint(HINT_SHOW);
  ESP_LOGI(TAG, "captured %s", ir_protocol_name(s_captured.protocol));
  ir_print_data(&s_captured);
  ui_feedback(UI_FB_READ);
}

// Re-transmit the captured signal — decoded frame, or raw fallback.
static void send_captured(void) {
  if (s_captured.protocol != IR_PROTO_UNKNOWN) {
    ir_store_send_data(&s_captured);
    return;
  }
  size_t n = 0;
  if (ir_get_last_raw(s_raw_buf, IR_MAX_SYMBOLS, &n) == ESP_OK && n > 0)
    ir_store_send_raw(s_raw_buf, n, IR_CARRIER_HZ_DEFAULT);
}

// Persist the captured signal to /sdcard/ir as a Flipper .ir file.
static void save_name_submit(const char *name, void *context) {
  (void)context;
  esp_err_t err = ESP_ERR_INVALID_STATE;
  if (!ir_store_exists(name)) {
    if (s_captured.protocol != IR_PROTO_UNKNOWN) {
      err = ir_store_save_data(name, &s_captured);
    } else {
      size_t count = 0;
      if (ir_get_last_raw(s_raw_buf, IR_MAX_SYMBOLS, &count) == ESP_OK && count > 0)
        err = ir_store_save_raw(name, s_raw_buf, count, IR_CARRIER_HZ_DEFAULT);
      else
        err = ESP_ERR_NOT_FOUND;
    }
  }
  if (err == ESP_OK) {
    s_saved = true;
    capture_result_set_title(&s_cr, name);
    capture_result_mark_saved(&s_cr);
    ui_feedback(UI_FB_WRITE);
    notify(NOTIFY_SAVED, "IR signal saved");
  } else {
    notify(NOTIFY_WARNING,
           err == ESP_ERR_INVALID_STATE ? "Name exists; choose another" : "Save failed; check SD");
    keyboard_open_filename("IR name (without .ir)", name, IR_STORE_NAME_MAX - 1, save_name_submit);
  }
}

static void save_captured(void) {
  char name[IR_STORE_NAME_MAX];
  if (s_captured.protocol != IR_PROTO_UNKNOWN)
    ir_store_name_for_data(&s_captured, name, sizeof(name));
  else
    ir_store_next_free("raw", name, sizeof(name));
  keyboard_open_filename("IR name (without .ir)", name, sizeof(name) - 1, save_name_submit);
}

static void show_options(void) {
  if (s_card != NULL) {
    lv_obj_del(s_card);
    s_card = NULL;
  }
  if (s_status_label)
    lv_obj_add_flag(s_status_label, LV_OBJ_FLAG_HIDDEN);
  if (s_detail_label)
    lv_obj_add_flag(s_detail_label, LV_OBJ_FLAG_HIDDEN);

  static char sub[24];
  static char val[32];
  if (s_is_ac) {
    snprintf(sub, sizeof(sub), "%s A/C", ir_ac_protocol_name(s_ac.protocol));
    snprintf(val,
             sizeof(val),
             "%s %dC %s %s",
             ir_ac_mode_name(s_ac.mode),
             (int)s_ac.temp_c,
             ir_ac_fan_name(s_ac.fan),
             s_ac.power ? "ON" : "OFF");
  } else if (s_captured.protocol != IR_PROTO_UNKNOWN) {
    snprintf(sub, sizeof(sub), "%s protocol", ir_protocol_name(s_captured.protocol));
    snprintf(val,
             sizeof(val),
             "cmd 0x%02lX / 0x%02lX",
             (unsigned long)s_captured.address,
             (unsigned long)s_captured.command);
  } else {
    snprintf(sub, sizeof(sub), "RAW capture");
    snprintf(val, sizeof(val), "unknown protocol");
  }

  capture_result_cfg_t cfg = {
      .accent = current_theme.border_accent,
      .card_icon = IR_ICON,
      .card_title = "Signal captured",
      .card_sub = sub,
      .card_value = val,
      .primary_label = "Send",
      .again_label = "Receive again",
  };
  s_cr = capture_result_create(s_screen, &cfg);
  s_state = ST_OPTIONS;
  set_hint(HINT_CAPTURED);
}

void ui_ir_receive_open(void) {
  ui_ir_receive_close();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  stop_listening();
  s_card = NULL;
  s_cr = (capture_result_t){0};
  s_state = ST_IDLE;
  s_saved = false;
  s_captured = (ir_data_t){0};
  s_is_ac = false;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);

  ui_chrome_header(s_screen, "Learn", "/assets/icons/settings_input_antenna.bin");

  s_status_label = lv_label_create(s_screen);
  if (s_status_label == NULL)
    goto cleanup;
  lv_label_set_text(s_status_label, STATUS_IDLE);
  lv_obj_set_style_text_color(s_status_label, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_status_label, LV_ALIGN_TOP_MID, 0, STATUS_Y);

  s_detail_label = lv_label_create(s_screen);
  if (s_detail_label == NULL)
    goto cleanup;
  lv_label_set_text(s_detail_label, "");
  lv_obj_set_style_text_color(s_detail_label, current_theme.border_accent, 0);
  lv_obj_set_style_text_font(s_detail_label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(s_detail_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_detail_label, LV_ALIGN_TOP_MID, 0, DETAIL_Y);

  s_waves = waves_create(s_screen, LV_ALIGN_TOP_MID, 0, WAVES_Y, NULL, IR_ICON);
  if (s_waves == NULL)
    goto cleanup;
  int32_t wave_size = ui_screen_h() - SIGNAL_BOTTOM - SIGNAL_HEIGHT - SIGNAL_GAP - WAVES_Y;
  if (wave_size > WAVES_MAX_SIZE)
    wave_size = WAVES_MAX_SIZE;
  lv_obj_set_size(s_waves, wave_size, wave_size);
  lv_obj_set_style_opa(s_waves, WAVES_IDLE_OPA, 0);
  s_sig = sigwave_create(s_screen, LV_ALIGN_BOTTOM_MID, 0, -SIGNAL_BOTTOM);
  if (s_sig == NULL)
    goto cleanup;
  lv_obj_add_flag(s_sig, LV_OBJ_FLAG_HIDDEN);

  s_hint_label = ui_chrome_footer(s_screen, HINT_IDLE);

  if (s_tick_timer == NULL)
    s_tick_timer = lv_timer_create(ir_receive_tick_cb, POLL_TICK_MS, NULL);
  if (s_tick_timer == NULL)
    goto cleanup;
  ui_input_set_screen_handler(ir_receive_input, NULL);

  ui_screen_load_owned(&s_screen, s_screen);
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate IR receive screen");
  ui_ir_receive_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  ui_switch_screen(SCREEN_IR_MENU);
  notify(NOTIFY_WARNING, "IR receive screen unavailable");
}

static void capturing_tick(void) {
  if (s_status_label == NULL)
    return;
  int dots = ((lv_tick_get() - s_capture_start) / DOT_CYCLE_MS) % 4;
  char buf[24];
  snprintf(buf,
           sizeof(buf),
           "%s%s",
           STATUS_BUSY,
           dots == 1   ? "."
           : dots == 2 ? ".."
           : dots == 3 ? "..."
                       : "");
  lv_label_set_text(s_status_label, buf);
}

// Return the screen to its idle "Press OK" state (used on capture error).
static void back_to_idle(void) {
  stop_listening();
  s_state = ST_IDLE;
  set_status(STATUS_IDLE, false);
  if (s_detail_label)
    lv_label_set_text(s_detail_label, "");
  if (s_waves) {
    lv_obj_remove_flag(s_waves, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(s_waves, WAVES_IDLE_OPA, 0);
  }
  if (s_sig)
    lv_obj_add_flag(s_sig, LV_OBJ_FLAG_HIDDEN);
  set_hint(HINT_IDLE);
}

static void poll_capture(void) {
  capturing_tick();
  ir_data_t d;
  ir_cap_status_t st = ir_capture_poll(&d);
  if (st == IR_CAP_GOT) {
    s_captured = d;
    size_t nsym = 0;
    s_is_ac = (ir_get_last_raw(s_raw_buf, IR_MAX_SYMBOLS, &nsym) == ESP_OK && nsym > 0 &&
               ir_ac_decode(s_raw_buf, nsym, &s_ac));
    build_captured_card();
  } else if (st == IR_CAP_TIMEOUT && s_listening) {
    // Nothing yet — re-arm and keep listening until a signal or the user cancels.
    ir_capture_reset();
    ir_capture_start(CAPTURE_WINDOW_MS);
  } else if (st == IR_CAP_ERROR) {
    // RX channel couldn't be brought up — don't spin forever on "Waiting...".
    back_to_idle();
    notify(NOTIFY_WARNING, "IR receiver unavailable");
  }
}

static void ir_receive_tick_cb(lv_timer_t *timer) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(timer);
    s_tick_timer = NULL;
    return;
  }

  if (s_state == ST_CAPTURING) {
    poll_capture();
  } else if (s_state == ST_CAPTURED) {
    if (lv_tick_get() - s_captured_at >= REVEAL_MS)
      show_options();
  }
}

static void ir_receive_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);
  const bool nav = press || (ev->action == INPUT_ACTION_REPEAT);

  if (ev->button == INPUT_BTN_BACK) {
    if (press) {
      stop_listening();
      ui_switch_screen(SCREEN_IR_MENU);
    }
    return;
  }

  if (s_state == ST_IDLE) {
    if (ev->button == INPUT_BTN_OK && press)
      start_capture();
  } else if (s_state == ST_OPTIONS) {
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
              send_captured();
              ui_feedback(UI_FB_EMULATE);
              notify(NOTIFY_INFO, "Signal sent");
              break;
            case CAP_ACT_SAVE:
              if (!s_saved)
                save_captured();
              break;
            case CAP_ACT_AGAIN:
              start_capture();
              break;
            case CAP_ACT_DISCARD:
              stop_listening();
              ui_switch_screen(SCREEN_IR_MENU);
              return;
            default:
              break;
          }
        }
        break;
      default:
        break;
    }
  }
}
