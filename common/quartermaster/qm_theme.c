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

#include "qm_theme.h"
#include <stddef.h>
static const char *const NAMES[] = {"Follow system", "Dark", "Light", "BWM", "WDGWars"};
/* Quartermaster Cardputer presets; system colors are supplied by TentacleOS. */
static const qm_ui_palette_t PALETTES[] = {
 {0x04070a,0x0d1317,0xf5b301,0xeaf1ed,0x889992,0x202d34,0xffb224},
 {0xf6f7f4,0xe9ece7,0x845a00,0x121816,0x525f59,0xbac2bb,0xa45000},
 {0x000000,0x120405,0xfd0000,0xffeeea,0xc4807c,0x5c1012,0xff8c28},
 {0x000000,0x080a14,0x00e5ff,0xe0e0e0,0x8b949e,0x004854,0xfbbf24}
};
const char *qm_theme_name(unsigned theme) { return theme < QM_THEME_COUNT ? NAMES[theme] : "Unknown"; }
bool qm_theme_palette(unsigned theme, qm_ui_palette_t *out) {
 if (!out || theme == QM_THEME_SYSTEM || theme >= QM_THEME_COUNT) return false;
 *out = PALETTES[theme-1]; return true;
}
