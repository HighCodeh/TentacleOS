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

#include "rf_audio_ui.h"
#include "rf_audio.h"
#include "ui_chrome.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "control_skin_ui.h"
#include "power_policy.h"
#include "input_manager.h"
#include "lvgl.h"
#include <stdio.h>
#define AUDIO_UI_MARGIN      8
#define AUDIO_UI_GAP         7
#define AUDIO_UI_UPDATE_MS   100
#define AUDIO_UI_CARD_HEIGHT 70
#define AUDIO_UI_BAR_HEIGHT  12
#define AUDIO_UI_PERCENT     100U
static lv_obj_t *s_screen, *s_mode, *s_name, *s_state, *s_detail, *s_bar, *s_footer;
static lv_timer_t *s_timer;
static bool s_open;
static bool s_live = true;
static lv_obj_t *label(lv_obj_t *parent, const char *value) {
  lv_obj_t *object = lv_label_create(parent);
  lv_obj_set_width(object, lv_pct(100));
  lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(object, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(object, current_theme.text_main, 0);
  lv_label_set_text(object, value);
  return object;
}
static void update(lv_timer_t *timer) {
  (void)timer;
  if (!s_open)
    return;
  rf_audio_status_t state;
  rf_audio_get_status(&state);
  const char *names[] = {"Ready",
                         "Waiting for Flipper",
                         "Receiving audio",
                         "Playing received audio",
                         "Verified and played",
                         "Reception failed",
                         "Stopping radio"};
  lv_label_set_text(s_name, state.name[0] ? state.name : "Voice / tones / melody");
  lv_label_set_text(
      s_mode, (state.active ? state.live : s_live) ? "FAST / 433.92 MHz" : "VERIFIED / 433.92 MHz");
  lv_label_set_text(s_state,
                    state.live && state.phase == RF_AUDIO_PLAYING ? "Live playback"
                    : state.live && state.phase == RF_AUDIO_DONE  ? "Live playback done"
                                                                  : names[state.phase]);
  uint32_t done = state.phase == RF_AUDIO_PLAYING ? state.played_samples : state.received;
  lv_bar_set_value(s_bar, state.total ? AUDIO_UI_PERCENT * done / state.total : 0, LV_ANIM_OFF);
  char text[128];
  if (state.error != ESP_OK)
    snprintf(text, sizeof(text), "%s\nOK retry", esp_err_to_name(state.error));
  else if (state.live && state.total)
    snprintf(text,
             sizeof(text),
             "Start %lu ms  /  gaps %lu\n%lu / %lu bytes",
             (unsigned long)state.start_latency_ms,
             (unsigned long)state.missing_samples,
             (unsigned long)state.received,
             (unsigned long)state.total);
  else if (state.integrity_ok)
    snprintf(text, sizeof(text), "CRC verified  %lu bytes\n8 kHz mono", (unsigned long)state.total);
  else if (state.total)
    snprintf(text,
             sizeof(text),
             "%lu / %lu bytes\n%lu damaged packets",
             (unsigned long)state.received,
             (unsigned long)state.total,
             (unsigned long)state.bad_crc);
  else
    snprintf(text,
             sizeof(text),
             s_live ? "FAST: play while receiving.\nLEFT switches mode."
                    : "VERIFIED: receive, check, play.\nLEFT switches mode.");
  lv_label_set_text(s_detail, text);
  ui_chrome_footer_set_text(
      s_footer, state.active ? "OK Stop   BACK Exit" : "LEFT Mode   OK Listen   BACK Exit");
}
void ui_rf_audio_close(void) {
  if (!s_open)
    return;
  power_policy_set_display_hold(s_screen, false);
  s_open = false;
  rf_audio_stop();
  if (s_timer) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
}
static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_rf_audio_close();
}
static void input(const input_event_t *event, void *context) {
  (void)context;
  if (!s_open || event->action != INPUT_ACTION_PRESS)
    return;
  if (event->button == INPUT_BTN_BACK) {
    rf_audio_stop();
    ui_switch_screen(SCREEN_SUBGHZ_MENU);
  } else if (event->button == INPUT_BTN_LEFT) {
    rf_audio_status_t state;
    rf_audio_get_status(&state);
    if (!state.active) {
      s_live = !s_live;
      update(NULL);
    }
  } else if (event->button == INPUT_BTN_OK && s_timer) {
    rf_audio_status_t state;
    rf_audio_get_status(&state);
    if (state.active)
      rf_audio_stop();
    else if (s_live)
      rf_audio_start_live();
    else
      rf_audio_start();
    update(NULL);
  }
}
void ui_rf_audio_open(void) {
  ui_rf_audio_close();
  s_screen = ui_chrome_screen_create();
  s_open = true;
  ui_chrome_header(s_screen, "RF Audio", NULL);
  lv_obj_t *body = lv_obj_create(s_screen);
  lv_obj_remove_style_all(body);
  lv_obj_set_pos(body, AUDIO_UI_MARGIN, UI_CHROME_HEADER_H + AUDIO_UI_MARGIN);
  lv_obj_set_size(body,
                  ui_screen_w() - 2 * AUDIO_UI_MARGIN,
                  ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - 2 * AUDIO_UI_MARGIN);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, AUDIO_UI_GAP, 0);
  lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  s_mode = label(body, "FAST / 433.92 MHz");
  lv_obj_t *card = lv_obj_create(body);
  lv_obj_set_width(card, lv_pct(100));
  control_skin_surface_init(card, AUDIO_UI_CARD_HEIGHT);
  lv_obj_set_style_pad_all(card, AUDIO_UI_MARGIN, 0);
  lv_obj_set_style_pad_row(card, AUDIO_UI_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  s_name = label(card, "Voice / tones / melody");
  s_state = label(card, "Ready");
  lv_obj_set_style_text_color(s_state, current_theme.border_accent, 0);
  s_bar = lv_bar_create(body);
  lv_obj_set_size(s_bar, lv_pct(100), AUDIO_UI_BAR_HEIGHT);
  lv_obj_set_style_bg_color(s_bar, current_theme.screen_base, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_bar, current_theme.border_accent, LV_PART_INDICATOR);
  s_detail = label(body, "Start here, then send on Flipper.");
  lv_label_set_long_mode(s_detail, LV_LABEL_LONG_WRAP);
  s_footer = ui_chrome_footer(s_screen, "LEFT Mode   OK Listen   BACK Exit");
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  s_timer = lv_timer_create(update, AUDIO_UI_UPDATE_MS, NULL);
  if (!s_timer)
    lv_label_set_text(s_state, "No memory; BACK to exit");
  power_policy_set_display_hold(s_screen, true);
  ui_input_set_screen_handler(input, NULL);
  if (s_timer)
    update(NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}
