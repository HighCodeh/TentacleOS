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

#include "subghz_receive_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "lvgl.h"

#include "keyboard_ui.h"
#include "control_skin_ui.h"
#include "led_control.h"
#include "notify_ui.h"
#include "subghz_receiver.h"
#include "subghz_send_ui.h"
#include "subghz_settings.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"
#include "ui_scroll.h"

static const char *TAG = "SUBGHZ_READ";

#define POLL_MS                   50
#define CONTENT_PAD               8
#define CONTENT_GAP               4
#define ROW_HEIGHT                40
#define ROW_PAD                   6
#define ROW_RADIUS                8
#define SCROLL_GUTTER             12
#define ROW_KEY_Y                 23
#define BADGE_WIDTH               40
#define DETAIL_SCROLL_STEP        32
#define ACTION_HEIGHT             28
#define HEADING_HEIGHT            24
#define DETAIL_SIZE               96
#define KEYBAR_HEIGHT             32
#define KEYBAR_SLOTS              3
#define KEYBAR_GAP                3
#define KEYBAR_PAD                4
#define INFO_HINT_HEIGHT          26
#define HERO_HEIGHT               86
#define HERO_LANDSCAPE_HEIGHT     70
#define DETAIL_PAIR_NAME_PERCENT  48
#define DETAIL_PAIR_VALUE_PERCENT 52
#define LISTENING_WIDTH           240
#define LISTENING_HEIGHT          320

extern const uint8_t LISTENING_GIF_START[] asm("_binary_subghz_listening_gif_start");
extern const uint8_t LISTENING_GIF_END[] asm("_binary_subghz_listening_gif_end");

#define MHZ_SCALE     1000000UL
#define KHZ_SCALE     1000UL
#define MS_PER_SECOND 1000UL

typedef enum {
  RECEIVE_LIST,
  RECEIVE_DETAIL,
  RECEIVE_INFO,
  RECEIVE_EXIT,
  RECEIVE_VIEW_COUNT
} subghz_receive_view_t;

static lv_obj_t *s_screen;
static lv_obj_t *s_content;
static lv_obj_t *s_status;
static lv_obj_t *s_frequency;
static lv_obj_t *s_count;
static lv_obj_t *s_list;
static lv_obj_t *s_empty;
static lv_obj_t *s_listening;
static lv_image_dsc_t s_listening_source;
static bool s_animation_paused;
static lv_obj_t *s_footer;
static lv_obj_t *s_detail;
static control_skin_action_t s_key_actions[KEYBAR_SLOTS];
static lv_obj_t *s_keycaps[KEYBAR_SLOTS];
static lv_obj_t *s_keynames[KEYBAR_SLOTS];
static lv_obj_t *s_rows[SUBGHZ_RX_HISTORY_CAPACITY];
static lv_obj_t *s_names[SUBGHZ_RX_HISTORY_CAPACITY];
static lv_obj_t *s_keys[SUBGHZ_RX_HISTORY_CAPACITY];
static lv_obj_t *s_badges[SUBGHZ_RX_HISTORY_CAPACITY];
static lv_timer_t *s_timer;
static subghz_receive_view_t s_view;
static subghz_settings_t s_config;
static subghz_rx_history_entry_t s_selected_entry;
static subghz_rx_history_status_t s_history;
static uint32_t s_selected;
static uint32_t s_row_count;
static uint32_t s_rendered_revision;
static bool s_is_open;
static bool s_is_paused;
static bool s_wants_detail;
static bool s_has_error;
static bool s_confirm_exit;
static bool s_keep_history;
static bool s_is_saving;
static char s_save_name[sizeof(s_selected_entry.result.save_name)];

static void render_list(void);
static void render_detail(void);
static void render_info(void);
static void refresh_list(void);
static void input(const input_event_t *event, void *context);

static void listening_delete(void) {
  if (s_empty != NULL) {
    lv_obj_delete(s_empty);
    s_empty = NULL;
    s_listening = NULL;
    lv_obj_remove_flag(s_footer, LV_OBJ_FLAG_HIDDEN);
  }
}

static void listening_pause(bool is_paused) {
  if (s_listening == NULL || s_animation_paused == is_paused)
    return;
  if (is_paused)
    lv_gif_pause(s_listening);
  else
    lv_gif_resume(s_listening);
  s_animation_paused = is_paused;
}

static bool listening_create(void) {
  s_listening_source =
      (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC,
                                  .cf = LV_COLOR_FORMAT_RAW_ALPHA,
                                  .w = LISTENING_WIDTH,
                                  .h = LISTENING_HEIGHT},
                       .data_size = (uint32_t)(LISTENING_GIF_END - LISTENING_GIF_START),
                       .data = LISTENING_GIF_START};
  s_listening = lv_gif_create(s_empty);
  if (s_listening == NULL)
    return false;
  lv_gif_set_color_format(s_listening, LV_COLOR_FORMAT_ARGB8888);
  lv_gif_set_src(s_listening, &s_listening_source);
  if (!lv_gif_is_loaded(s_listening)) {
    ESP_LOGE(TAG, "Cannot load listening animation");
    lv_obj_delete(s_listening);
    s_listening = NULL;
    return false;
  }
  /* The decoder leaves untouched transparent canvas pixels uninitialized. */
  const lv_image_dsc_t *frame = lv_image_get_src(s_listening);
  memset((void *)frame->data, 0, frame->data_size);
  lv_gif_restart(s_listening);
  lv_gif_set_loop_count(s_listening, -1);
  s_animation_paused = false;
  lv_obj_update_layout(s_empty);
  int32_t width = lv_obj_get_content_width(s_empty);
  int32_t height = lv_obj_get_content_height(s_empty);
  int32_t scale =
      LV_MIN(width * LV_SCALE_NONE / LISTENING_WIDTH, height * LV_SCALE_NONE / LISTENING_HEIGHT);
  lv_obj_add_flag(s_listening, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_image_set_pivot(s_listening, 0, 0);
  lv_image_set_scale(s_listening, scale);
  lv_image_set_antialias(s_listening, true);
  lv_obj_set_pos(s_listening,
                 (width - LISTENING_WIDTH * scale / LV_SCALE_NONE) / 2,
                 height - LISTENING_HEIGHT * scale / LV_SCALE_NONE);
  lv_obj_add_flag(s_footer, LV_OBJ_FLAG_HIDDEN);
  listening_pause(s_is_paused || s_has_error);
  return true;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, lv_color_t color) {
  lv_obj_t *object = lv_label_create(parent);
  lv_obj_set_width(object, lv_pct(100));
  lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
  lv_label_set_text(object, text);
  lv_obj_set_style_text_font(object, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(object, color, 0);
  return object;
}

static void container(lv_obj_t *object, bool can_scroll) {
  lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(object, 0, 0);
  lv_obj_set_style_pad_all(object, 0, 0);
  lv_obj_set_style_pad_row(object, CONTENT_GAP, 0);
  lv_obj_set_flex_flow(object, LV_FLEX_FLOW_COLUMN);
  if (can_scroll) {
    ui_scroll_vertical(object);

  } else {
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
  }
}

static void keybar_create(void) {
  s_footer = lv_obj_create(s_screen);
  container(s_footer, false);
  lv_obj_set_size(s_footer, ui_screen_w(), KEYBAR_HEIGHT);
  lv_obj_align(s_footer, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_pad_hor(s_footer, KEYBAR_PAD, 0);
  lv_obj_set_style_pad_column(s_footer, KEYBAR_GAP, 0);
  lv_obj_set_flex_flow(s_footer, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(
      s_footer, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (uint32_t i = 0; i < KEYBAR_SLOTS; ++i) {
    s_key_actions[i] = control_skin_action_create(s_footer, i == 1);
    lv_obj_set_width(s_key_actions[i].root, 0);
    lv_obj_set_flex_grow(s_key_actions[i].root, 1);
    s_keycaps[i] = s_key_actions[i].icon;
    s_keynames[i] = s_key_actions[i].label;
  }
}

static void
keybar(control_glyph_t left_symbol, const char *left, const char *center, const char *back) {
  control_skin_action_set(&s_key_actions[0], left_symbol, left);
  control_skin_action_set(&s_key_actions[1], CONTROL_GLYPH_OK, center);
  control_skin_action_set(&s_key_actions[2], CONTROL_GLYPH_BACK, back);
}

static void list_keybar(void) {
  keybar(CONTROL_GLYPH_LEFT,
         s_history.is_full ? "Full"
         : s_has_error     ? "Retry"
         : s_is_paused     ? "Start"
                           : "Pause",
         "Open",
         "Back");
}

static void highlight(void) {
  for (uint32_t i = 0; i < s_row_count; ++i) {
    bool is_selected = i == s_selected;
    control_skin_surface_state(s_rows[i], is_selected ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
  }
  if (s_selected < s_row_count)
    lv_obj_scroll_to_view(s_rows[s_selected], LV_ANIM_OFF);
}

static void start_rx(void) {
  if (subghz_receiver_is_running())
    return;
  esp_err_t error =
      subghz_receiver_start_configured(SUBGHZ_MODE_READ, &s_config.radio, s_config.freq);
  s_has_error = error != ESP_OK;
  if (s_has_error) {
    s_is_paused = true;
    ESP_LOGE(TAG, "Cannot resume Read: %s", esp_err_to_name(error));
    led_signal_error();
  }
}

static void resume_list(void) {
  s_wants_detail = false;
  s_is_paused = s_history.is_full;
  render_list();
  if (!s_is_paused)
    start_rx();
}

static void refresh_list(void) {
  if (!subghz_receiver_history_status(&s_history))
    return;
  if (s_history.revision == s_rendered_revision)
    return;
  uint32_t previous_count = s_row_count;
  for (uint32_t i = 0; i < s_history.count; ++i) {
    subghz_rx_history_entry_t entry;
    if (!subghz_receiver_history_get(i, &entry))
      return;
    if (i >= s_row_count) {
      s_rows[i] = lv_obj_create(s_list);
      container(s_rows[i], false);
      lv_obj_set_layout(s_rows[i], LV_LAYOUT_NONE);
      lv_obj_set_size(s_rows[i], lv_pct(100), ROW_HEIGHT);
      lv_obj_set_style_pad_all(s_rows[i], 0, 0);
      lv_obj_set_style_radius(s_rows[i], ROW_RADIUS, 0);
      lv_obj_set_style_border_width(s_rows[i], 1, 0);
      control_skin_surface_init(s_rows[i], ROW_HEIGHT);
      s_names[i] = label(s_rows[i], "", current_theme.text_main);
      lv_obj_set_pos(s_names[i], ROW_PAD, ROW_PAD);
      lv_obj_set_width(s_names[i],
                       ui_screen_w() - CONTENT_PAD * 2 - BADGE_WIDTH - ROW_PAD * 3 - SCROLL_GUTTER);
      lv_obj_set_height(s_names[i], ROW_KEY_Y - ROW_PAD);
      lv_obj_set_style_text_font(s_names[i], &lv_font_montserrat_14, 0);
      lv_label_set_long_mode(s_names[i], LV_LABEL_LONG_DOT);
      s_keys[i] = label(s_rows[i], "", current_theme.text_main);
      lv_obj_set_pos(s_keys[i], ROW_PAD, ROW_KEY_Y);
      lv_obj_set_width(s_keys[i], ui_screen_w() - CONTENT_PAD * 2 - ROW_PAD * 2 - SCROLL_GUTTER);
      lv_obj_set_height(s_keys[i], lv_font_montserrat_12.line_height);
      lv_label_set_long_mode(s_keys[i], LV_LABEL_LONG_DOT);
      s_badges[i] = label(s_rows[i], "", current_theme.text_secondary);
      lv_obj_set_width(s_badges[i], BADGE_WIDTH);
      lv_obj_set_style_text_align(s_badges[i], LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_radius(s_badges[i], ROW_RADIUS, 0);
      lv_obj_align(s_badges[i], LV_ALIGN_TOP_RIGHT, -ROW_PAD, ROW_PAD);
      s_row_count = i + 1;
    }
    lv_label_set_text(s_names[i], entry.result.decoded ? entry.result.name_buf : "RAW signal");
    if (entry.result.decoded) {
      if (entry.result.data.is_format_only)
        lv_label_set_text(s_keys[i], "Format only");
      else if (entry.result.data.key_text[0])
        lv_label_set_text(s_keys[i], entry.result.data.key_text);
      else
        lv_label_set_text_fmt(s_keys[i], "%08lX", (unsigned long)entry.result.data.raw_value);
    } else
      lv_label_set_text_fmt(s_keys[i], "%lu pulses", (unsigned long)entry.result.pulse_count);
    lv_label_set_text(s_badges[i], entry.is_saved ? LV_SYMBOL_OK : "");
  }
  if (s_row_count) {
    listening_delete();
    if (s_selected >= s_row_count)
      s_selected = s_row_count - 1;
    if (previous_count != s_row_count)
      highlight();
  }
  if (s_history.count > previous_count)
    ui_feedback(UI_FB_READ);
  s_rendered_revision = s_history.revision;
}

static void render_list(void) {
  listening_delete();
  lv_obj_clean(s_content);
  s_view = RECEIVE_LIST;
  s_row_count = 0;
  s_rendered_revision = UINT32_MAX;
  memset(s_rows, 0, sizeof(s_rows));
  lv_obj_t *heading = lv_obj_create(s_content);
  container(heading, false);
  lv_obj_set_layout(heading, LV_LAYOUT_NONE);
  lv_obj_set_size(heading, lv_pct(100), HEADING_HEIGHT);
  s_frequency = label(heading, "", current_theme.border_accent);
  lv_obj_set_width(s_frequency, ui_screen_w() - CONTENT_PAD * 2 - BADGE_WIDTH);
  lv_obj_set_style_text_font(s_frequency, &lv_font_montserrat_14, 0);
  lv_obj_align(s_frequency, LV_ALIGN_LEFT_MID, 0, 0);
  s_count = label(heading, "0", current_theme.text_secondary);
  lv_obj_set_width(s_count, BADGE_WIDTH);
  lv_obj_set_style_text_font(s_count, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_align(s_count, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(s_count, LV_ALIGN_RIGHT_MID, 0, 0);
  s_status = label(s_content, "Listening", current_theme.text_secondary);
  s_list = lv_obj_create(s_content);
  container(s_list, true);
  lv_obj_set_style_pad_right(s_list, SCROLL_GUTTER, 0);
  lv_obj_set_width(s_list, lv_pct(100));
  lv_obj_set_height(s_list, 0);
  lv_obj_set_flex_grow(s_list, 1);
  lv_obj_update_layout(s_content);
  int32_t visible_rows = (lv_obj_get_height(s_list) + CONTENT_GAP) / (ROW_HEIGHT + CONTENT_GAP);
  if (visible_rows > 0) {
    lv_obj_set_flex_grow(s_list, 0);
    lv_obj_set_height(s_list, visible_rows * (ROW_HEIGHT + CONTENT_GAP) - CONTENT_GAP);
  }
  if (!s_history.count) {
    s_empty = lv_obj_create(s_screen);
    container(s_empty, false);
    lv_obj_set_layout(s_empty, LV_LAYOUT_NONE);
    lv_obj_set_pos(s_empty, 0, 0);
    lv_obj_set_size(s_empty, ui_screen_w(), ui_screen_h());
    lv_obj_move_to_index(s_empty, 0);
    if (!listening_create()) {
      lv_obj_t *hint = label(s_empty, "Press a remote button", current_theme.text_secondary);
      lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_center(hint);
    }
  }
  list_keybar();
  refresh_list();
  highlight();
}

static void detail_pair(lv_obj_t *parent, const char *name, const char *value) {
  lv_obj_t *row = lv_obj_create(parent);
  container(row, false);
  lv_obj_set_size(row, lv_pct(100), ACTION_HEIGHT);
  lv_obj_set_layout(row, LV_LAYOUT_NONE);
  lv_obj_t *key = label(row, name, current_theme.text_secondary);
  lv_obj_set_width(key, lv_pct(DETAIL_PAIR_NAME_PERCENT));
  lv_obj_align(key, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t *text = label(row, value, current_theme.text_main);
  lv_obj_set_width(text, lv_pct(DETAIL_PAIR_VALUE_PERCENT));
  lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(text, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void detail_body(subghz_receive_view_t view, const char *title) {
  s_view = view;
  listening_delete();
  lv_obj_clean(s_content);
  s_status = label(s_content, title, current_theme.border_accent);
  lv_obj_set_style_text_font(s_status, &lv_font_montserrat_16, 0);
  s_detail = lv_obj_create(s_content);
  container(s_detail, true);
  lv_obj_set_style_pad_right(s_detail, SCROLL_GUTTER, 0);
  lv_obj_set_width(s_detail, lv_pct(100));
  lv_obj_set_height(s_detail, 0);
  lv_obj_set_flex_grow(s_detail, 1);
}

static void render_detail(void) {
  if (!subghz_receiver_history_get(s_selected, &s_selected_entry))
    return;
  s_wants_detail = false;
  subghz_rx_result_t *result = &s_selected_entry.result;
  detail_body(RECEIVE_DETAIL, result->decoded ? result->name_buf : "RAW signal");
  char text[DETAIL_SIZE];
  lv_obj_t *hero = lv_obj_create(s_detail);
  container(hero, false);
  lv_obj_set_size(
      hero, lv_pct(100), ui_screen_w() > ui_screen_h() ? HERO_LANDSCAPE_HEIGHT : HERO_HEIGHT);
  lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  if (result->data.is_format_only)
    snprintf(text, sizeof(text), "Format only");
  else if (result->decoded && result->data.key_text[0])
    snprintf(text, sizeof(text), "%s", result->data.key_text);
  else
    snprintf(text,
             sizeof(text),
             result->decoded ? "%08lX" : "%lu pulses",
             (unsigned long)(result->decoded ? result->data.raw_value : result->pulse_count));
  lv_obj_t *code = label(hero, text, current_theme.text_main);
  lv_obj_set_style_text_font(code, &lv_font_montserrat_24, 0);
  lv_label_set_long_mode(code, LV_LABEL_LONG_SCROLL_CIRCULAR);
  snprintf(text,
           sizeof(text),
           "%lu.%03lu MHz  %s",
           (unsigned long)(result->freq / MHZ_SCALE),
           (unsigned long)((result->freq % MHZ_SCALE) / KHZ_SCALE),
           cc1101_config_is_fsk(&result->radio) ? "FSK" : "OOK");
  label(hero, text, current_theme.text_secondary);
  if (result->decoded) {
    snprintf(text, sizeof(text), "%u bit", result->data.bit_count);
    label(hero, text, current_theme.text_secondary);
  }
  snprintf(text, sizeof(text), "%lu", (unsigned long)s_selected_entry.receptions);
  detail_pair(s_detail, "Received", text);
  if (result->has_rssi)
    snprintf(text, sizeof(text), "%d dBm", result->rssi_dbm);
  else
    snprintf(text, sizeof(text), "--");
  detail_pair(s_detail, "Peak RSSI", text);
  if (s_selected_entry.is_saved)
    label(s_detail, result->save_name, current_theme.text_secondary);
  if (result->is_limited)
    label(s_detail, "Partial capture", current_theme.text_secondary);
  if (result->data.is_format_only) {
    keybar(CONTROL_GLYPH_RIGHT, "Info", s_selected_entry.is_saved ? "Saved" : "Save", "Back");
    return;
  }
  lv_obj_t *info = lv_obj_create(s_content);
  container(info, false);
  lv_obj_set_size(info, lv_pct(100), INFO_HINT_HEIGHT);
  lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(info, KEYBAR_GAP, 0);
  lv_obj_set_flex_align(info, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  control_skin_action_t info_action = control_skin_action_create(info, false);
  control_skin_action_set(&info_action, CONTROL_GLYPH_RIGHT, "Info");
  keybar(CONTROL_GLYPH_LEFT, "Send", s_selected_entry.is_saved ? "Saved" : "Save", "Back");
}

static void render_info(void) {
  detail_body(RECEIVE_INFO, "Signal info");
  subghz_rx_result_t *result = &s_selected_entry.result;
  char text[DETAIL_SIZE];
  if (result->data.is_format_only) {
    label(s_detail, "RX only (no payload)", current_theme.text_main);
  } else if (result->decoded) {
    snprintf(text, sizeof(text), "%08lX", (unsigned long)result->data.serial);
    detail_pair(s_detail, "Serial", text);
    snprintf(text, sizeof(text), "%u", result->data.btn);
    detail_pair(s_detail, "Button", text);
  } else {
    label(s_detail, "Unknown protocol", current_theme.text_main);
  }
  snprintf(
      text,
      sizeof(text),
      "%lu kHz%s",
      (unsigned long)(cc1101_config_value(&result->radio, CC1101_CONFIG_BANDWIDTH) / KHZ_SCALE),
      cc1101_config_is_custom(&result->radio) ? " *" : "");
  detail_pair(s_detail, "RX filter", text);
  snprintf(text, sizeof(text), "%lu", (unsigned long)result->matching_frames);
  detail_pair(s_detail, "Frames", text);
  snprintf(text,
           sizeof(text),
           "%lu / %lu",
           (unsigned long)result->pulse_count,
           (unsigned long)result->frame_count);
  detail_pair(s_detail, "Pulses / blocks", text);
  snprintf(text,
           sizeof(text),
           "%lu.%03lu s",
           (unsigned long)(result->elapsed_ms / MS_PER_SECOND),
           (unsigned long)(result->elapsed_ms % MS_PER_SECOND));
  detail_pair(s_detail, "First burst", text);
  if (!result->data.is_format_only) {
    snprintf(text, sizeof(text), "%lu us", (unsigned long)result->analysis.estimated_te);
    detail_pair(s_detail, "TE estimate", text);
  }
  if (result->decoded && result->data.protocol_fields[0]) {
    label(s_detail, "Protocol fields", current_theme.text_secondary);
    label(s_detail, result->data.protocol_fields, current_theme.text_main);
  }
  if (result->is_limited)
    label(s_detail, "Buffer or time limit reached", current_theme.text_secondary);
  keybar(CONTROL_GLYPH_VERTICAL, "Scroll", "Done", "Back");
}

static void save_submit(const char *name, void *context) {
  (void)context;
  if (!s_is_open || s_view != RECEIVE_DETAIL)
    return;
  snprintf(s_save_name, sizeof(s_save_name), "%s", name);
  esp_err_t error = subghz_receiver_save_async(s_selected_entry.result.seq, name);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Save failed: %s", esp_err_to_name(error));
    led_signal_error();
    if (error == ESP_ERR_NOT_FOUND) {
      notify(NOTIFY_WARNING, "Capture no longer available");
      return;
    }
    notify(NOTIFY_WARNING,
           error == ESP_ERR_INVALID_STATE ? "Name exists; choose another"
                                          : "Not saved; check microSD");
    keyboard_open_filename(
        "Signal name", name, sizeof(s_selected_entry.result.save_name) - 1, save_submit);
    return;
  }
  s_is_saving = true;
  lv_label_set_text(s_status, "Saving...");
}

static void request_exit(void) {
  s_is_paused = true;
  listening_pause(true);
  subghz_receiver_stop();
  bool has_unsaved = false;
  for (uint32_t i = 0; i < s_history.count; ++i) {
    subghz_rx_history_entry_t entry;
    if (subghz_receiver_history_get(i, &entry) && !entry.is_saved)
      has_unsaved = true;
  }
  if (!has_unsaved) {
    ui_switch_screen(SCREEN_SUBGHZ_MENU);
    return;
  }
  s_view = RECEIVE_EXIT;
  s_confirm_exit = false;
  listening_delete();
  lv_obj_clean(s_content);
  lv_obj_t *title = label(s_content, "Discard signals?", current_theme.text_main);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
  label(s_content, "Unsaved signals will be lost.", current_theme.text_secondary);
  s_status = label(s_content, "> Keep signals\n  Discard and exit", current_theme.text_main);
  keybar(CONTROL_GLYPH_HORIZONTAL, "Pick", "Keep", "Back");
}

static void tick(lv_timer_t *timer) {
  (void)timer;
  if (!s_is_open)
    return;
  if (s_is_saving) {
    esp_err_t save_error;
    if (!subghz_receiver_save_complete(s_selected_entry.result.seq, &save_error))
      return;
    s_is_saving = false;
    render_detail();
    if (save_error == ESP_OK) {
      ESP_LOGI(TAG, "Saved received signal: %s", s_save_name);
      led_signal_info();
      ui_feedback(UI_FB_WRITE);
      notify(NOTIFY_SAVED, "Saved to microSD");
    } else {
      ESP_LOGE(TAG, "Save failed: %s", esp_err_to_name(save_error));
      led_signal_error();
      notify(NOTIFY_WARNING,
             save_error == ESP_ERR_INVALID_STATE ? "Name exists; choose another"
                                                 : "Not saved; check microSD");
      keyboard_open_filename("Signal name", s_save_name, sizeof(s_save_name) - 1, save_submit);
    }
    return;
  }
  if (s_wants_detail && !subghz_receiver_is_running()) {
    render_detail();
    return;
  }
  if (s_view != RECEIVE_LIST)
    return;
  refresh_list();
  if (s_history.is_full)
    s_is_paused = true;
  esp_err_t error = subghz_receiver_get_error();
  if (error != ESP_OK && !s_has_error) {
    s_has_error = s_is_paused = true;
    ESP_LOGE(TAG, "Read stopped: %s", esp_err_to_name(error));
    led_signal_error();
  }
  bool is_running = subghz_receiver_is_running();
  if (!s_is_paused && !s_has_error && !is_running)
    start_rx();
  listening_pause(s_is_paused || s_has_error || !subghz_receiver_is_running());
  const char *phase = s_wants_detail      ? "Pausing"
                      : s_history.is_full ? "History full"
                      : s_has_error       ? "RX error"
                      : s_is_paused       ? "Paused"
                                          : "Listening";
  lv_label_set_text(s_status, phase);
  list_keybar();
  lv_label_set_text_fmt(s_count, "%lu", (unsigned long)s_history.count);
  subghz_rx_progress_t progress;
  uint32_t frequency = s_config.freq;
  if (subghz_receiver_get_progress(&progress)) {
    frequency = progress.frequency_hz;
    if (!s_is_paused && progress.phase == SUBGHZ_RX_PHASE_ANALYZING)
      lv_label_set_text(s_status, "Analyzing");
  }
  lv_label_set_text_fmt(s_frequency,
                        "%lu.%03lu MHz",
                        (unsigned long)(frequency / MHZ_SCALE),
                        (unsigned long)((frequency % MHZ_SCALE) / KHZ_SCALE));
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  bool is_press = event->action == INPUT_ACTION_PRESS;
  bool is_navigation = is_press || event->action == INPUT_ACTION_REPEAT;
  if (!s_is_open || s_is_saving || !is_navigation)
    return;
  if (event->button == INPUT_BTN_BACK && is_press) {
    if (s_view == RECEIVE_LIST)
      request_exit();
    else if (s_view == RECEIVE_INFO)
      render_detail();
    else
      resume_list();
    return;
  }
  if (s_view == RECEIVE_EXIT) {
    if (is_press && (event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT)) {
      s_confirm_exit = !s_confirm_exit;
      keybar(CONTROL_GLYPH_HORIZONTAL, "Pick", s_confirm_exit ? "Exit" : "Keep", "Back");
      lv_label_set_text(s_status,
                        s_confirm_exit ? "  Keep signals\n> Discard and exit"
                                       : "> Keep signals\n  Discard and exit");
    } else if (is_press && event->button == INPUT_BTN_OK) {
      if (s_confirm_exit)
        ui_switch_screen(SCREEN_SUBGHZ_MENU);
      else
        resume_list();
    }
    return;
  }
  if (s_view == RECEIVE_DETAIL || s_view == RECEIVE_INFO) {
    if (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) {
      ui_scroll_move(s_detail,
                     event->button == INPUT_BTN_UP ? -DETAIL_SCROLL_STEP : DETAIL_SCROLL_STEP);
    } else if (is_press && s_view == RECEIVE_INFO && event->button == INPUT_BTN_OK) {
      render_detail();
    } else if (is_press && s_view == RECEIVE_DETAIL) {
      if (event->button == INPUT_BTN_RIGHT) {
        render_info();
      } else if (event->button == INPUT_BTN_OK && !s_selected_entry.is_saved) {
        keyboard_open_filename("Signal name",
                               s_selected_entry.result.save_name,
                               sizeof(s_selected_entry.result.save_name) - 1,
                               save_submit);
      } else if (event->button == INPUT_BTN_LEFT && !s_selected_entry.result.data.is_format_only) {
        esp_err_t error = ui_subghz_send_capture(s_selected_entry.result.seq);
        if (error == ESP_OK) {
          s_keep_history = true;
          ui_subghz_send_return_to_continuous();
          ui_switch_screen(SCREEN_SUBGHZ_SEND);
        } else {
          ESP_LOGE(TAG, "Cannot prepare signal: %s", esp_err_to_name(error));
          led_signal_error();
          notify(NOTIFY_WARNING, "Cannot prepare signal");
        }
      }
    }
    return;
  }
  if (s_wants_detail)
    return;
  if (event->button == INPUT_BTN_UP && s_selected > 0) {
    --s_selected;
    highlight();
    ui_feedback(UI_FB_NAV);
  } else if (event->button == INPUT_BTN_DOWN && s_selected + 1 < s_row_count) {
    ++s_selected;
    highlight();
    ui_feedback(UI_FB_NAV);
  } else if (is_press && event->button == INPUT_BTN_LEFT && !s_history.is_full) {
    s_is_paused = !s_is_paused;
    if (s_is_paused)
      subghz_receiver_stop();
    else {
      s_has_error = false;
      start_rx();
    }
    listening_pause(s_is_paused || s_has_error);
  } else if (is_press && event->button == INPUT_BTN_OK && s_selected < s_row_count) {
    s_wants_detail = s_is_paused = true;
    subghz_receiver_stop();
    if (!subghz_receiver_is_running())
      render_detail();
  }
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == s_screen)
    ui_subghz_receive_stop();
}

void ui_subghz_receive_open(void) {
  ui_subghz_receive_stop();
  lv_obj_t *previous = s_screen;
  s_screen = NULL;
  if (previous != NULL)
    lv_obj_delete(previous);
  s_config = subghz_settings_get();
  if (!s_keep_history) {
    subghz_receiver_discard();
    s_selected = 0;
  }
  s_keep_history = false;
  s_history = (subghz_rx_history_status_t){0};
  subghz_receiver_history_status(&s_history);
  s_wants_detail = s_has_error = s_is_saving = false;
  s_is_paused = s_history.is_full;
  s_is_open = true;
  s_screen = ui_chrome_screen_create();
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  ui_chrome_header(s_screen, "READ CONTINUOUS", "/assets/icons/sensors.bin");
  s_content = lv_obj_create(s_screen);
  container(s_content, false);
  lv_obj_set_pos(s_content, 0, UI_CHROME_HEADER_H);
  lv_obj_set_size(s_content, ui_screen_w(), ui_screen_h() - UI_CHROME_HEADER_H - KEYBAR_HEIGHT);
  lv_obj_set_style_pad_all(s_content, CONTENT_PAD, 0);
  keybar_create();
  render_list();
  s_timer = lv_timer_create(tick, POLL_MS, NULL);
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
  if (s_timer == NULL) {
    s_has_error = s_is_paused = true;
    listening_pause(true);
    lv_label_set_text(s_status, "Cannot start Read");
    ESP_LOGE(TAG, "Cannot allocate Read timer");
    led_signal_error();
    return;
  }
  if (!s_is_paused)
    start_rx();
  tick(NULL);
}

void ui_subghz_receive_stop(void) {
  if (!s_is_open)
    return;
  s_is_open = false;
  listening_delete();
  s_wants_detail = false;
  if (s_timer != NULL) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  subghz_receiver_stop();
  if (!s_keep_history)
    subghz_receiver_discard();
}

bool ui_subghz_receive_is_open(void) {
  return s_is_open;
}
