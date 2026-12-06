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

#include "toggle_ui.h"

#include "esp_log.h"
#include "ui_theme.h"

static const char *TAG = "TOGGLE_UI";

#define DOT_SIZE 19
#define TOGGLE_W 52
#define TOGGLE_H 24

#define COLOR_OFF_TOP current_theme.bg_item_top
#define COLOR_OFF_BOT current_theme.bg_secondary
#define COLOR_ON_TOP  current_theme.border_accent
#define COLOR_ON_BOT  current_theme.border_accent

static void apply_style(toggle_ui_t *toggle) {
  bool on = toggle->state;

  if (on) {
    lv_obj_set_style_bg_color(toggle->obj, COLOR_ON_TOP, 0);
    lv_obj_set_style_bg_grad_color(toggle->obj, COLOR_ON_BOT, 0);
    lv_obj_set_style_bg_color(toggle->dot, COLOR_OFF_TOP, 0);
    lv_obj_set_style_bg_grad_color(toggle->dot, COLOR_OFF_BOT, 0);
  } else {
    lv_obj_set_style_bg_color(toggle->obj, COLOR_OFF_TOP, 0);
    lv_obj_set_style_bg_grad_color(toggle->obj, COLOR_OFF_BOT, 0);
    lv_obj_set_style_bg_color(toggle->dot, COLOR_ON_TOP, 0);
    lv_obj_set_style_bg_grad_color(toggle->dot, COLOR_ON_BOT, 0);
  }
}

void toggle_ui_create(toggle_ui_t *toggle, lv_obj_t *parent) {
  if (toggle == NULL)
    return;
  *toggle = (toggle_ui_t){0};

  toggle->obj = lv_obj_create(parent);
  if (toggle->obj == NULL)
    goto cleanup;
  lv_obj_set_size(toggle->obj, TOGGLE_W, TOGGLE_H);
  lv_obj_remove_flag(toggle->obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(toggle->obj, 12, 0);
  lv_obj_set_style_bg_opa(toggle->obj, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_grad_dir(toggle->obj, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_border_width(toggle->obj, 0, 0);
  lv_obj_set_style_pad_left(toggle->obj, 3, 0);
  lv_obj_set_style_pad_right(toggle->obj, 3, 0);

  toggle->dot = lv_obj_create(toggle->obj);
  if (toggle->dot == NULL)
    goto cleanup;
  lv_obj_set_size(toggle->dot, DOT_SIZE, DOT_SIZE);
  lv_obj_remove_flag(toggle->dot, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(toggle->dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(toggle->dot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_grad_dir(toggle->dot, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_border_width(toggle->dot, 0, 0);
  lv_obj_align(toggle->dot, LV_ALIGN_LEFT_MID, 0, 0);

  apply_style(toggle);
  return;
cleanup:
  if (toggle->obj != NULL)
    lv_obj_delete(toggle->obj);
  *toggle = (toggle_ui_t){0};
  ESP_LOGE(TAG, "Cannot allocate toggle");
}

void toggle_ui_set(toggle_ui_t *toggle, bool on) {
  if (toggle == NULL || toggle->obj == NULL || toggle->dot == NULL)
    return;
  if (toggle->state == on)
    return;
  toggle->state = on;
  apply_style(toggle);

  if (on) {
    lv_obj_align(toggle->dot, LV_ALIGN_RIGHT_MID, 0, 0);
  } else {
    lv_obj_align(toggle->dot, LV_ALIGN_LEFT_MID, 0, 0);
  }
}

void toggle_ui_toggle(toggle_ui_t *toggle) {
  if (toggle != NULL)
    toggle_ui_set(toggle, !toggle->state);
}

bool toggle_ui_get(toggle_ui_t *toggle) {
  return toggle != NULL && toggle->state;
}
