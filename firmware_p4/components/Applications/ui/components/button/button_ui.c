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

#include "button_ui.h"

#include "esp_log.h"

#include "assets_manager.h"
#include "control_skin_ui.h"
#include "ui_theme.h"

#define BUTTON_PAD      10
#define BUTTON_GAP      8
#define BUTTON_DOT_SIZE 12

static const char *TAG = "BUTTON_UI";

static void refresh(button_ui_t *button) {
  control_skin_surface_state(button->obj,
                             button->is_dim        ? CONTROL_SKIN_DISABLED
                             : button->is_selected ? CONTROL_SKIN_FOCUS
                                                   : CONTROL_SKIN_REST);
  lv_label_set_long_mode(button->label,
                         button->is_selected && !button->is_dim ? LV_LABEL_LONG_SCROLL_CIRCULAR
                                                                : LV_LABEL_LONG_DOT);
}

button_ui_t button_ui_create(lv_obj_t *parent,
                             lv_coord_t width,
                             lv_coord_t height,
                             const char *text,
                             const char *icon_path,
                             const lv_color_t *dot_color) {
  button_ui_t b = {0};

  b.obj = lv_obj_create(parent);
  if (b.obj == NULL)
    goto cleanup;
  lv_obj_set_size(b.obj, width, height);
  lv_obj_remove_flag(b.obj, LV_OBJ_FLAG_SCROLLABLE);
  control_skin_surface_init(b.obj, height);
  lv_obj_set_style_bg_opa(b.obj, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(b.obj, 0, 0);
  lv_obj_set_style_pad_hor(b.obj, BUTTON_PAD, 0);
  lv_obj_set_flex_flow(b.obj, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(b.obj, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(b.obj, BUTTON_GAP, 0);

  if (dot_color) {
    b.dot = lv_obj_create(b.obj);
    if (b.dot == NULL)
      goto cleanup;
    lv_obj_set_size(b.dot, BUTTON_DOT_SIZE, BUTTON_DOT_SIZE);
    lv_obj_remove_flag(b.dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(b.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b.dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b.dot, *dot_color, 0);
    lv_obj_set_style_border_width(b.dot, 0, 0);
  }

  if (icon_path) {
    lv_image_dsc_t *dsc = assets_get(icon_path);
    if (dsc) {
      b.icon = lv_image_create(b.obj);
      if (b.icon == NULL)
        goto cleanup;
      lv_image_set_src(b.icon, dsc);
    }
  }

  b.label = lv_label_create(b.obj);
  if (b.label == NULL)
    goto cleanup;
  lv_obj_set_width(b.label, 0);
  lv_obj_set_flex_grow(b.label, 1);
  lv_obj_set_style_text_align(b.label, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(b.label, LV_LABEL_LONG_DOT);
  lv_label_set_text(b.label, text ? text : "");
  lv_obj_set_style_text_color(b.label, current_theme.text_main, 0);
  lv_obj_set_style_text_font(b.label, &lv_font_montserrat_12, 0);
  lv_obj_set_height(b.label, lv_font_get_line_height(&lv_font_montserrat_12));

  return b;

cleanup:
  ESP_LOGE(TAG, "Cannot create button");
  if (b.obj != NULL)
    lv_obj_delete(b.obj);
  return (button_ui_t){0};
}

void button_ui_set_selected(button_ui_t *btn, bool selected) {
  if (!btn || !btn->obj)
    return;
  btn->is_selected = selected;
  refresh(btn);
}

void button_ui_set_dim(button_ui_t *btn, bool dim) {
  if (!btn || !btn->obj)
    return;
  btn->is_dim = dim;
  refresh(btn);
}

void button_ui_set_text(button_ui_t *btn, const char *text) {
  if (!btn || !btn->label)
    return;
  lv_label_set_text(btn->label, text ? text : "");
}
