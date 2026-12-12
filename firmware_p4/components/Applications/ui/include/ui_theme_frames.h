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

#ifndef UI_THEME_FRAMES_H
#define UI_THEME_FRAMES_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Tint built-in coverflow pixels in place; never alter theme overrides. */
void ui_theme_frames_apply(const char *path,
                           const char *file,
                           lv_draw_buf_t *buffer,
                           lv_color_t accent);

#ifdef __cplusplus
}
#endif
#endif
