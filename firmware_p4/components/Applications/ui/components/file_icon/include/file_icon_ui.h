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

#ifndef FILE_ICON_UI_H
#define FILE_ICON_UI_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  FILE_ICON_FOLDER,
  FILE_ICON_SUBGHZ,
  FILE_ICON_RAW,
  FILE_ICON_NFC,
  FILE_ICON_RFID,
  FILE_ICON_IR,
  FILE_ICON_AUDIO,
  FILE_ICON_VIDEO,
  FILE_ICON_IMAGE,
  FILE_ICON_TEXT,
  FILE_ICON_SCRIPT,
  FILE_ICON_FILE,
  FILE_ICON_COUNT
} file_icon_kind_t;

lv_obj_t *file_icon_ui_create(lv_obj_t *parent, file_icon_kind_t kind, int width);
void file_icon_ui_set(lv_obj_t *icon, file_icon_kind_t kind);

#ifdef __cplusplus
}
#endif
#endif
