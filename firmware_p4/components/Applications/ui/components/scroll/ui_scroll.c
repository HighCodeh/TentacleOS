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

#include "ui_scroll.h"

#include "ui_theme.h"

#define SCROLL_WIDTH       4
#define SCROLL_RADIUS      2
#define SCROLL_BORDER      1
#define SCROLL_INSET       2
#define SCROLL_DURATION_MS 150

void ui_scroll_style(lv_obj_t *content) {
  if (content == NULL)
    return;
  lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_width(content, SCROLL_WIDTH, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(content, SCROLL_RADIUS, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(content, current_theme.border_accent, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(content, LV_OPA_COVER, LV_PART_SCROLLBAR);
  lv_obj_set_style_border_width(content, SCROLL_BORDER, LV_PART_SCROLLBAR);
  lv_obj_set_style_border_color(content, current_theme.text_secondary, LV_PART_SCROLLBAR);
  lv_obj_set_style_pad_right(content, SCROLL_INSET, LV_PART_SCROLLBAR);
  lv_obj_set_style_pad_top(content, SCROLL_INSET, LV_PART_SCROLLBAR);
  lv_obj_set_style_pad_bottom(content, SCROLL_INSET, LV_PART_SCROLLBAR);
  lv_obj_set_style_anim_duration(content, SCROLL_DURATION_MS, 0);
}

void ui_scroll_vertical(lv_obj_t *content) {
  if (content == NULL)
    return;
  ui_scroll_style(content);
  lv_obj_add_flag(content, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM);
  lv_obj_set_scroll_dir(content, LV_DIR_VER);
  lv_obj_set_scroll_snap_y(content, LV_SCROLL_SNAP_NONE);
}

void ui_scroll_move(lv_obj_t *content, int32_t delta_y) {
  if (content == NULL)
    return;
  lv_obj_update_layout(content);
  int32_t maximum = lv_obj_get_scroll_top(content) + lv_obj_get_scroll_bottom(content);
  if (maximum < 0)
    maximum = 0;
  int64_t target = (int64_t)lv_obj_get_scroll_y(content) + delta_y;
  if (target < 0)
    target = 0;
  if (target > maximum)
    target = maximum;
  lv_obj_scroll_to_y(content, (int32_t)target, LV_ANIM_OFF);
}

void ui_scroll_reveal(lv_obj_t *item) {
  if (item != NULL)
    lv_obj_scroll_to_view(item, LV_ANIM_ON);
}
