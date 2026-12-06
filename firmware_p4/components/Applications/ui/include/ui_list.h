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

#ifndef UI_LIST_H
#define UI_LIST_H

#include "lvgl.h"
#include "file_icon_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_LIST_ROW_HEIGHT 56
#define UI_LIST_ROW_GAP    6
#define UI_LIST_SIDE_PAD   6

typedef struct {
  const char *title;
  const char *detail;
  file_icon_kind_t icon;
} ui_list_entry_t;

typedef struct {
  lv_obj_t *root;
  lv_obj_t *title;
  lv_obj_t *detail;
} ui_list_row_t;

typedef struct {
  lv_obj_t *root;
  lv_obj_t *icon;
  lv_obj_t *title;
  lv_obj_t *value;
} ui_list_value_row_t;

typedef struct {
  lv_obj_t *content;
  lv_obj_t *before;
  lv_obj_t *after;
} ui_list_window_t;

/** Keep a pooled list's scrollbar proportional to the complete collection. */
ui_list_window_t ui_list_window_create(lv_obj_t *content);
void ui_list_window_set(ui_list_window_t *window, uint32_t total, uint32_t first, uint32_t visible);

/** Full content area between the shared header and footer. Parent owns all widgets. */
lv_obj_t *ui_list_create(lv_obj_t *parent);
void ui_list_style(lv_obj_t *content);
/** Centered empty/error state within the shared screen content bounds. */
lv_obj_t *ui_list_empty_create(lv_obj_t *parent,
                               const char *title,
                               const char *detail,
                               file_icon_kind_t icon);
ui_list_row_t ui_list_row_create(lv_obj_t *parent, const ui_list_entry_t *entry);
void ui_list_row_focus(lv_obj_t *row, bool is_selected);

/** Compact setting/action row; NULL value omits the value column. */
ui_list_value_row_t ui_list_value_row_create(lv_obj_t *parent,
                                             int32_t width,
                                             int32_t height,
                                             const char *symbol,
                                             const char *title,
                                             const char *value);
void ui_list_value_row_focus(lv_obj_t *row, bool is_selected);

#ifdef __cplusplus
}
#endif
#endif
