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

#ifndef QM_THEME_H
#define QM_THEME_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { QM_THEME_SYSTEM, QM_THEME_DARK, QM_THEME_LIGHT, QM_THEME_BWM,
               QM_THEME_WDGWARS, QM_THEME_COUNT } qm_theme_t;
typedef struct { uint32_t background, surface, accent, text, muted, rule, warning; } qm_ui_palette_t;
const char *qm_theme_name(unsigned theme);
bool qm_theme_palette(unsigned theme, qm_ui_palette_t *out);
#ifdef __cplusplus
}
#endif
#endif
