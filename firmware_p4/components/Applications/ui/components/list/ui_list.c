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

#include "ui_list.h"

#include <limits.h>

#include "esp_log.h"

#include "control_skin_ui.h"
#include "ui_chrome.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_theme.h"

#define EMPTY_WIDTH        200
#define EMPTY_HEIGHT       112
#define EMPTY_PADDING      10
#define EMPTY_ICON_SIZE    24
#define EMPTY_DETAIL_LINES 2

#define ROW_VALUE_PERCENT     30
#define ROW_VALUE_TITLE_INDEX 1
#define ROW_ICON_SIZE         24
#define ROW_PADDING           6
#define ROW_BODY_INDEX        1
#define ROW_TITLE_INDEX       0
#define ROW_DETAIL_INDEX      1

static const char *TAG = "UI_LIST";

void ui_list_style(lv_obj_t *content) {
  if (content == NULL)
    return;
  lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(content, 0, 0);
  lv_obj_set_style_radius(content, 0, 0);
  lv_obj_set_style_pad_all(content, UI_LIST_SIDE_PAD, 0);
  lv_obj_set_style_pad_right(content, UI_LIST_SIDE_PAD + UI_SCROLL_GUTTER, 0);
  lv_obj_set_style_pad_row(content, UI_LIST_ROW_GAP, 0);
  lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
  ui_scroll_vertical(content);
}

lv_obj_t *ui_list_create(lv_obj_t *parent) {
  lv_obj_t *content = lv_obj_create(parent);
  if (content == NULL) {
    ESP_LOGE(TAG, "Cannot create list");
    return NULL;
  }
  lv_obj_set_size(content, lv_pct(100), ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H);
  lv_obj_align(content, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H);
  ui_list_style(content);
  return content;
}

lv_obj_t *ui_list_empty_create(lv_obj_t *parent,
                               const char *title,
                               const char *detail,
                               file_icon_kind_t icon) {
  lv_obj_t *card = control_skin_card_create(
      parent, LV_MIN(EMPTY_WIDTH, ui_screen_w() - EMPTY_PADDING * 2), EMPTY_HEIGHT);
  if (card == NULL)
    goto cleanup;
  const int content_height = ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H;
  lv_obj_align(card, LV_ALIGN_TOP_MID, 0, UI_CHROME_HEADER_H + (content_height - EMPTY_HEIGHT) / 2);
  lv_obj_set_style_pad_all(card, EMPTY_PADDING, 0);
  lv_obj_set_style_pad_row(card, UI_LIST_ROW_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (file_icon_ui_create(card, icon, EMPTY_ICON_SIZE) == NULL)
    goto cleanup;
  lv_obj_t *heading = lv_label_create(card);
  if (heading == NULL)
    goto cleanup;
  lv_obj_set_size(heading, LV_PCT(100), lv_font_get_line_height(&lv_font_montserrat_14));
  lv_label_set_long_mode(heading, LV_LABEL_LONG_DOT);
  lv_label_set_text(heading, title != NULL ? title : "");
  lv_obj_set_style_text_font(heading, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(heading, current_theme.text_main, 0);
  lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t *caption = lv_label_create(card);
  if (caption == NULL)
    goto cleanup;
  lv_obj_set_size(
      caption, LV_PCT(100), EMPTY_DETAIL_LINES * lv_font_get_line_height(&lv_font_montserrat_12));
  lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
  lv_label_set_text(caption, detail != NULL ? detail : "");
  lv_obj_set_style_text_font(caption, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(caption, current_theme.text_secondary, 0);
  lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
  return card;
cleanup:
  ESP_LOGE(TAG, "Cannot create empty list state");
  if (card != NULL)
    lv_obj_delete(card);
  return NULL;
}

ui_list_row_t ui_list_row_create(lv_obj_t *parent, const ui_list_entry_t *entry) {
  ui_list_row_t row = {0};
  if (parent == NULL || entry == NULL)
    return row;
  row.root = lv_obj_create(parent);
  if (row.root == NULL)
    goto cleanup;
  lv_obj_set_size(row.root, lv_pct(100), UI_LIST_ROW_HEIGHT);
  lv_obj_remove_flag(row.root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  control_skin_surface_init(row.root, UI_LIST_ROW_HEIGHT);
  lv_obj_set_style_bg_opa(row.root, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(row.root, ROW_PADDING, 0);
  lv_obj_set_style_pad_column(row.root, ROW_PADDING, 0);
  lv_obj_set_flex_flow(row.root, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (file_icon_ui_create(row.root, entry->icon, ROW_ICON_SIZE) == NULL)
    goto cleanup;
  lv_obj_t *body = lv_obj_create(row.root);
  if (body == NULL)
    goto cleanup;
  lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(body, 0, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(body, 1);
  lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(body, 0, 0);
  lv_obj_set_style_pad_all(body, 0, 0);
  lv_obj_set_style_pad_row(body, 0, 0);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  row.title = lv_label_create(body);
  row.detail = lv_label_create(body);
  if (row.title == NULL || row.detail == NULL)
    goto cleanup;
  lv_label_set_text(row.title, entry->title != NULL ? entry->title : "");
  lv_label_set_text(row.detail, entry->detail != NULL ? entry->detail : "");
  lv_obj_set_width(row.title, lv_pct(100));
  lv_obj_set_width(row.detail, lv_pct(100));
  lv_obj_set_style_text_font(row.title, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_font(row.detail, &lv_font_montserrat_12, 0);
  lv_obj_set_height(row.title, lv_font_get_line_height(&lv_font_montserrat_14));
  lv_obj_set_height(row.detail, lv_font_get_line_height(&lv_font_montserrat_12));
  ui_list_row_focus(row.root, false);
  return row;

cleanup:
  ESP_LOGE(TAG, "Cannot create list row");
  if (row.root != NULL)
    lv_obj_delete(row.root);
  return (ui_list_row_t){0};
}

void ui_list_row_focus(lv_obj_t *row, bool is_selected) {
  if (row == NULL)
    return;
  control_skin_surface_state(row, is_selected ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
  lv_obj_t *body = lv_obj_get_child(row, ROW_BODY_INDEX);
  if (body == NULL)
    return;
  lv_obj_t *title = lv_obj_get_child(body, ROW_TITLE_INDEX);
  lv_obj_t *detail = lv_obj_get_child(body, ROW_DETAIL_INDEX);
  if (title == NULL || detail == NULL)
    return;
  lv_obj_set_style_text_color(title, current_theme.text_main, 0);
  lv_obj_set_style_text_color(detail, current_theme.text_secondary, 0);
  lv_label_set_long_mode(title, is_selected ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
  lv_label_set_long_mode(detail, is_selected ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
}

ui_list_window_t ui_list_window_create(lv_obj_t *content) {
  ui_list_window_t window = {.content = content};
  if (content == NULL)
    return (ui_list_window_t){0};
  window.before = lv_obj_create(content);
  window.after = lv_obj_create(content);
  if (window.before == NULL || window.after == NULL)
    goto cleanup;
  lv_obj_t *spacers[] = {window.before, window.after};
  for (size_t i = 0; i < sizeof(spacers) / sizeof(spacers[0]); ++i) {
    lv_obj_remove_style_all(spacers[i]);
    lv_obj_remove_flag(spacers[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(spacers[i], 1);
    lv_obj_add_flag(spacers[i], LV_OBJ_FLAG_HIDDEN);
  }
  return window;
cleanup:
  ESP_LOGE(TAG, "Cannot create list window");
  if (window.before != NULL)
    lv_obj_delete(window.before);
  if (window.after != NULL)
    lv_obj_delete(window.after);
  return (ui_list_window_t){0};
}

void ui_list_window_set(ui_list_window_t *window,
                        uint32_t total,
                        uint32_t first,
                        uint32_t visible) {
  if (window == NULL || window->content == NULL)
    return;
  const uint32_t stride = UI_LIST_ROW_HEIGHT + UI_LIST_ROW_GAP;
  const uint32_t limit = INT32_MAX / stride;
  if (total > limit)
    total = limit;
  if (first > total)
    first = total;
  if (visible > total - first)
    visible = total - first;
  uint32_t remaining[] = {first, total - first - visible};
  lv_obj_t *spacers[] = {window->before, window->after};
  lv_obj_move_to_index(window->before, 0);
  lv_obj_move_to_index(window->after, -1);
  for (size_t i = 0; i < sizeof(spacers) / sizeof(spacers[0]); ++i) {
    if (remaining[i] == 0) {
      lv_obj_add_flag(spacers[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_set_height(spacers[i], remaining[i] * stride - UI_LIST_ROW_GAP);
      lv_obj_remove_flag(spacers[i], LV_OBJ_FLAG_HIDDEN);
    }
  }
  lv_obj_update_layout(window->content);
  int32_t target = first * stride;
  ui_scroll_move(window->content, target - lv_obj_get_scroll_y(window->content));
}

ui_list_value_row_t ui_list_value_row_create(lv_obj_t *parent,
                                             int32_t width,
                                             int32_t height,
                                             const char *symbol,
                                             const char *title,
                                             const char *value) {
  ui_list_value_row_t row = {0};
  row.root = lv_obj_create(parent);
  if (row.root == NULL)
    goto cleanup;
  lv_obj_remove_flag(row.root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(row.root, width, height);
  control_skin_surface_init(row.root, height);
  lv_obj_set_style_pad_hor(row.root, ROW_PADDING, 0);
  lv_obj_set_style_pad_ver(row.root, 0, 0);
  lv_obj_set_style_pad_column(row.root, ROW_PADDING, 0);
  lv_obj_set_flex_flow(row.root, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  row.icon = lv_label_create(row.root);
  row.title = lv_label_create(row.root);
  if (row.icon == NULL || row.title == NULL)
    goto cleanup;
  lv_label_set_text(row.icon, symbol != NULL ? symbol : "");
  lv_obj_set_size(row.icon, ROW_ICON_SIZE, lv_font_get_line_height(&lv_font_montserrat_14));
  lv_obj_set_style_text_font(row.icon, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(row.icon, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(row.title, title != NULL ? title : "");
  lv_obj_set_width(row.title, 0);
  lv_obj_set_flex_grow(row.title, 1);
  lv_obj_set_height(row.title, lv_font_get_line_height(&lv_font_montserrat_14));
  lv_obj_set_style_text_font(row.title, &lv_font_montserrat_14, 0);
  if (value != NULL) {
    row.value = lv_label_create(row.root);
    if (row.value == NULL)
      goto cleanup;
    lv_label_set_text(row.value, value);
    lv_obj_set_width(row.value, LV_PCT(ROW_VALUE_PERCENT));
    lv_obj_set_height(row.value, lv_font_get_line_height(&lv_font_montserrat_14));
    lv_obj_set_style_text_font(row.value, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(row.value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(row.value, LV_LABEL_LONG_DOT);
  }
  ui_list_value_row_focus(row.root, false);
  return row;

cleanup:
  ESP_LOGE(TAG, "Cannot allocate value row");
  if (row.root != NULL)
    lv_obj_delete(row.root);
  return (ui_list_value_row_t){0};
}

void ui_list_value_row_focus(lv_obj_t *row, bool is_selected) {
  if (row == NULL)
    return;
  control_skin_surface_state(row, is_selected ? CONTROL_SKIN_FOCUS : CONTROL_SKIN_REST);
  for (uint32_t i = 0; i < lv_obj_get_child_count(row); ++i) {
    lv_obj_t *label = lv_obj_get_child(row, i);
    lv_obj_set_style_text_color(label,
                                i == ROW_VALUE_TITLE_INDEX ? current_theme.text_main
                                : is_selected              ? current_theme.border_accent
                                                           : current_theme.text_secondary,
                                0);
    if (i == ROW_VALUE_TITLE_INDEX)
      lv_label_set_long_mode(label,
                             is_selected ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
  }
}
