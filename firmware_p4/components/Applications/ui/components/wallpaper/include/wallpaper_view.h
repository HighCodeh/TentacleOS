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

#ifndef WALLPAPER_VIEW_H
#define WALLPAPER_VIEW_H
#include "lvgl.h"
#include "tos_config.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct wallpaper_view wallpaper_view_t;
wallpaper_view_t *wallpaper_view_create(lv_obj_t *parent, const tos_wallpaper_config_t *config);
void wallpaper_view_destroy(wallpaper_view_t *view);
bool wallpaper_view_failed(const wallpaper_view_t *view);
bool wallpaper_view_ready(const wallpaper_view_t *view);
bool wallpaper_view_supports(const char *filename);
#ifdef __cplusplus
}
#endif
#endif
