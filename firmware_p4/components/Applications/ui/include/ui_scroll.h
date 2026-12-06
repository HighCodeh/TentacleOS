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

#ifndef UI_SCROLL_H
#define UI_SCROLL_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_SCROLL_GUTTER 10
#define UI_SCROLL_STEP   24

/** The shared scrollbar follows LVGL content geometry without a timer or owned buffer. */
void ui_scroll_style(lv_obj_t *content);
void ui_scroll_vertical(lv_obj_t *content);
void ui_scroll_move(lv_obj_t *content, int32_t delta_y);
void ui_scroll_reveal(lv_obj_t *item);

#ifdef __cplusplus
}
#endif

#endif
