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

#ifndef UI_CAROUSEL_H
#define UI_CAROUSEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_CAROUSEL_SLOTS  5
#define UI_CAROUSEL_CENTER 2

typedef struct {
  int32_t x;
  int32_t y;
  int32_t scale;
  int32_t opacity;
  int32_t depth;
} ui_carousel_pose_t;

extern const ui_carousel_pose_t g_ui_carousel_main[UI_CAROUSEL_SLOTS];
extern const ui_carousel_pose_t g_ui_carousel_compact[UI_CAROUSEL_SLOTS];

/** Returns a visible slot or -1 for invalid/off-screen entries. */
int32_t ui_carousel_slot(int32_t item, int32_t selected, int32_t count);

#ifdef __cplusplus
}
#endif
#endif
