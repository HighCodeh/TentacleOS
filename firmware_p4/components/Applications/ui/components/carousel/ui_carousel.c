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

#include "ui_carousel.h"

#include "lvgl.h"

const ui_carousel_pose_t g_ui_carousel_main[UI_CAROUSEL_SLOTS] = {
    {-120, -25, 128, LV_OPA_40, 0},
    {-75, -12, 184, LV_OPA_70, 1},
    {0, 0, 256, LV_OPA_COVER, 2},
    {75, -12, 184, LV_OPA_70, 1},
    {120, -25, 128, LV_OPA_40, 0},
};

const ui_carousel_pose_t g_ui_carousel_compact[UI_CAROUSEL_SLOTS] = {
    {-94, -14, 117, LV_OPA_50, 0},
    {-50, -6, 161, LV_OPA_80, 1},
    {0, 0, 234, LV_OPA_COVER, 2},
    {50, -6, 161, LV_OPA_80, 1},
    {94, -14, 117, LV_OPA_50, 0},
};

int32_t ui_carousel_slot(int32_t item, int32_t selected, int32_t count) {
  if (count <= 0 || item < 0 || item >= count || selected < 0 || selected >= count)
    return -1;
  int32_t distance = item - selected;
  if (distance < 0)
    distance += count;
  if (distance > count / 2)
    distance -= count;
  if (distance < -UI_CAROUSEL_CENTER || distance > UI_CAROUSEL_CENTER)
    return -1;
  return UI_CAROUSEL_CENTER + distance;
}
