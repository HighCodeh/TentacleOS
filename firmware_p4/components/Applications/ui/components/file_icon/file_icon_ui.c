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

#include "file_icon_ui.h"

#include "esp_log.h"

#include "ui_theme.h"

#define FILE_ICON_WIDTH     32
#define FILE_ICON_HEIGHT    40
#define FILE_ICON_BODY_MIX  160
#define FILE_ICON_SHADE_MIX 128
#define FILE_ICON_LAYERS    2

#include "file_icon_data.inc"

static const char *TAG = "FILE_ICON";

void file_icon_ui_set(lv_obj_t *icon, file_icon_kind_t kind) {
  if (icon == NULL)
    return;
  if (kind < 0 || kind >= FILE_ICON_COUNT)
    kind = FILE_ICON_FILE;
  const lv_color_t colors[] = {
      lv_color_mix(current_theme.border_accent, current_theme.screen_base, FILE_ICON_BODY_MIX),
      lv_color_mix(current_theme.text_main, current_theme.border_accent, FILE_ICON_SHADE_MIX)};
  for (unsigned i = 0; i < FILE_ICON_LAYERS; ++i) {
    lv_obj_t *layer = lv_obj_get_child(icon, i);
    lv_image_set_src(layer, FILE_LAYERS[kind][i]);
    lv_obj_set_style_image_recolor(layer, colors[i], 0);
    lv_obj_set_style_image_recolor_opa(layer, LV_OPA_COVER, 0);
  }
}

lv_obj_t *file_icon_ui_create(lv_obj_t *parent, file_icon_kind_t kind, int width) {
  lv_obj_t *icon = lv_obj_create(parent);
  if (icon == NULL)
    goto cleanup;
  lv_obj_remove_style_all(icon);
  lv_obj_remove_flag(icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  int height = width * FILE_ICON_HEIGHT / FILE_ICON_WIDTH;
  lv_obj_set_size(icon, width, height);
  for (unsigned i = 0; i < FILE_ICON_LAYERS; ++i) {
    lv_obj_t *layer = lv_image_create(icon);
    if (layer == NULL)
      goto cleanup;
    lv_obj_set_size(layer, width, height);
    lv_image_set_inner_align(layer, LV_IMAGE_ALIGN_STRETCH);
  }
  file_icon_ui_set(icon, kind);
  return icon;

cleanup:
  ESP_LOGE(TAG, "Cannot create file icon");
  if (icon != NULL)
    lv_obj_delete(icon);
  return NULL;
}
