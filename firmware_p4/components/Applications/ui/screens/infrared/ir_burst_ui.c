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

#include "ir_burst_ui.h"

#include "esp_attr.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

#include "control_skin_ui.h"
#include "ui_metrics.h"
#include "ir_store.h"
#include "notify_ui.h"
#include "sigwave_ui.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_semantic.h"
#include "ui_theme.h"

static const char *TAG = "IR_BURST_UI";

#define IR_BURST_ICON  "/assets/icons/bolt.bin"
#define CONTENT_MARGIN 12
#define CONTENT_WIDTH  (ui_screen_w() - CONTENT_MARGIN * 2)
#define STATUS_Y       (UI_CHROME_HEADER_H + 6)
#define COUNT_Y        (STATUS_Y + 20)
#define BAR_Y          (COUNT_Y + 20)
#define BAR_H          8
#define CARD_Y         (BAR_Y + BAR_H + 8)
#define LOG_Y          (ui_screen_h() - UI_CHROME_FOOTER_H - 20)
#define CARD_H         (LOG_Y - CARD_Y - 6)
#define LABEL_H        16

#define BURST_TICK_MS 180

#define STATUS_BUSY  "Bursting..."
#define STATUS_DONE  "Burst complete!"
#define STATUS_EMPTY "No saved signals"
#define HINT_BUSY    "BACK to cancel"
#define HINT_DONE    "BACK = Exit"

static lv_obj_t *s_screen = NULL;
static lv_timer_t *s_burst_timer = NULL;
static lv_obj_t *s_status_label = NULL;
static lv_obj_t *s_count_label = NULL;
static lv_obj_t *s_bar = NULL;
static lv_obj_t *s_card = NULL;
static lv_obj_t *s_caption = NULL;
static lv_obj_t *s_sig = NULL;
static lv_obj_t *s_log_label = NULL;
static lv_obj_t *s_footer = NULL;
static int s_sent = 0;

EXT_RAM_BSS_ATTR static ir_store_entry_t s_entries[IR_STORE_MAX_ENTRIES];
static int s_total = 0;

static void ir_burst_input(const input_event_t *ev, void *ctx);
static void burst_tick_cb(lv_timer_t *timer);

void ui_ir_burst_close(void) {
  if (s_burst_timer != NULL) {
    lv_timer_delete(s_burst_timer);
    s_burst_timer = NULL;
  }
}

static void screen_deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen) {
    ui_ir_burst_close();
    s_screen = NULL;
    s_status_label = NULL;
    s_count_label = NULL;
    s_bar = NULL;
    s_card = NULL;
    s_caption = NULL;
    s_sig = NULL;
    s_log_label = NULL;
    s_footer = NULL;
  }
}

void ui_ir_burst_open(void) {
  ui_ir_burst_close();
  if (s_screen != NULL) {
    lv_obj_del(s_screen);
    s_screen = NULL;
  }
  s_sent = 0;
  s_burst_timer = NULL;
  s_card = NULL;
  s_sig = NULL;
  s_caption = NULL;

  s_total = ir_store_list(s_entries, IR_STORE_MAX_ENTRIES);
  if (s_total < 0)
    s_total = 0;

  s_screen = ui_chrome_screen_create();
  if (s_screen == NULL)
    goto cleanup;
  lv_obj_add_event_cb(s_screen, screen_deleted, LV_EVENT_DELETE, NULL);

  ui_chrome_header(s_screen, "IR BURST", IR_BURST_ICON);

  s_status_label = lv_label_create(s_screen);
  if (s_status_label == NULL)
    goto cleanup;
  lv_label_set_text(s_status_label, s_total > 0 ? STATUS_BUSY : STATUS_EMPTY);
  lv_obj_set_style_text_color(s_status_label, current_theme.text_main, 0);
  lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_status_label, LV_ALIGN_TOP_MID, 0, STATUS_Y);

  s_count_label = lv_label_create(s_screen);
  if (s_count_label == NULL)
    goto cleanup;
  lv_label_set_text_fmt(s_count_label, "0 / %d files", s_total);
  lv_obj_set_style_text_color(s_count_label, current_theme.text_secondary, 0);
  lv_obj_set_style_text_font(s_count_label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(s_count_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_count_label, LV_ALIGN_TOP_MID, 0, COUNT_Y);

  s_bar = control_skin_progress_create(s_screen);
  if (s_bar == NULL)
    goto cleanup;
  lv_obj_set_size(s_bar, CONTENT_WIDTH, BAR_H);
  lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, BAR_Y);
  lv_obj_set_style_radius(s_bar, 4, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_bar, current_theme.border_inactive, LV_PART_MAIN);
  lv_obj_set_style_bg_grad_dir(s_bar, LV_GRAD_DIR_NONE, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(s_bar, 4, LV_PART_INDICATOR);
  lv_obj_set_style_bg_grad_dir(s_bar, LV_GRAD_DIR_NONE, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_bar_set_range(s_bar, 0, s_total > 0 ? s_total : 1);
  lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);

  s_card = lv_obj_create(s_screen);
  if (s_card == NULL)
    goto cleanup;
  lv_obj_set_size(s_card, CONTENT_WIDTH, CARD_H);
  control_skin_surface_init(s_card, CARD_H);
  lv_obj_align(s_card, LV_ALIGN_TOP_MID, 0, CARD_Y);

  s_caption = lv_label_create(s_card);
  if (s_caption == NULL)
    goto cleanup;
  lv_label_set_text(s_caption, "IR emitter  38 kHz");
  lv_obj_set_style_text_color(s_caption, current_theme.border_accent, 0);
  lv_obj_set_style_text_font(s_caption, &lv_font_montserrat_12, 0);
  lv_obj_align(s_caption, LV_ALIGN_TOP_MID, 0, 0);

  s_sig = sigwave_create(s_card, LV_ALIGN_BOTTOM_MID, 0, -2);
  if (s_sig == NULL)
    goto cleanup;

  s_log_label = lv_label_create(s_screen);
  if (s_log_label == NULL)
    goto cleanup;
  lv_label_set_text(s_log_label, s_total > 0 ? "" : "Capture signals in Learn first");
  lv_obj_set_style_text_color(s_log_label, current_theme.text_secondary, 0);
  lv_obj_set_style_text_font(s_log_label, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(s_log_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_size(s_log_label, CONTENT_WIDTH, LABEL_H);
  lv_label_set_long_mode(s_log_label, LV_LABEL_LONG_DOT);
  lv_obj_align(s_log_label, LV_ALIGN_TOP_MID, 0, LOG_Y);

  s_footer = ui_chrome_footer(s_screen, s_total > 0 ? HINT_BUSY : HINT_DONE);

  ui_input_set_screen_handler(ir_burst_input, NULL);

  if (s_total > 0) {
    s_burst_timer = lv_timer_create(burst_tick_cb, BURST_TICK_MS, NULL);
    if (s_burst_timer == NULL)
      goto cleanup;
  }
  ui_screen_load_owned(&s_screen, s_screen);
  return;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate IR burst screen");
  ui_ir_burst_close();
  if (s_screen != NULL)
    lv_obj_delete(s_screen);
  ui_switch_screen(SCREEN_IR_MENU);
  notify(NOTIFY_WARNING, "IR burst screen unavailable");
}

// Transmit the first signal of file s_entries[idx]; returns true on success.
static bool burst_send_one(int idx) {
  if (idx < 0 || idx >= s_total)
    return false;
  ir_file_t f;
  ir_file_init(&f);
  bool ok = false;
  if (ir_store_load(s_entries[idx].path, &f) == ESP_OK && f.count > 0)
    ok = (ir_store_send_signal(&f.signals[0]) == ESP_OK);
  ir_file_free(&f);
  return ok;
}

static void burst_tick_cb(lv_timer_t *timer) {
  if (lv_screen_active() != s_screen) {
    lv_timer_delete(timer);
    if (s_burst_timer == timer)
      s_burst_timer = NULL;
    return;
  }

  bool ok = burst_send_one(s_sent);
  s_sent++;
  lv_label_set_text_fmt(s_count_label, "%d / %d files", s_sent, s_total);
  if (s_bar)
    lv_bar_set_value(s_bar, s_sent, LV_ANIM_OFF);
  if (s_log_label)
    lv_label_set_text_fmt(s_log_label, "> %-16s %s", s_entries[s_sent - 1].name, ok ? "OK" : "--");

  if (s_sent >= s_total) {
    lv_label_set_text(s_status_label, STATUS_DONE);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(UI_COL_SUCCESS), 0);
    lv_label_set_text_fmt(s_count_label, "%d / %d files", s_total, s_total);
    if (s_footer)
      ui_chrome_footer_set_text(s_footer, HINT_DONE);
    if (s_log_label)
      lv_obj_add_flag(s_log_label, LV_OBJ_FLAG_HIDDEN);

    if (s_sig) {
      lv_obj_del(s_sig);
      s_sig = sigwave_create_static(s_card, LV_ALIGN_BOTTOM_MID, 0, -2);
    }
    if (s_caption) {
      lv_label_set_text_fmt(s_caption, "%d signals sent", s_total);
      lv_obj_set_style_text_color(s_caption, current_theme.text_main, 0);
      lv_obj_set_style_text_font(s_caption, &lv_font_montserrat_14, 0);
    }

    ESP_LOGI(TAG, "burst complete: %d signals", s_total);
    ui_feedback(UI_FB_WRITE);
    notify(NOTIFY_SAVED, "Burst sent");

    lv_timer_delete(timer);
    s_burst_timer = NULL;
  }
}

static void ir_burst_input(const input_event_t *ev, void *ctx) {
  (void)ctx;
  const bool press = (ev->action == INPUT_ACTION_PRESS);

  switch (ev->button) {
    case INPUT_BTN_BACK:
      if (press) {
        ESP_LOGI(TAG, "burst cancelled");
        ui_switch_screen(SCREEN_IR_MENU);
      }
      break;
    default:
      break;
  }
}
