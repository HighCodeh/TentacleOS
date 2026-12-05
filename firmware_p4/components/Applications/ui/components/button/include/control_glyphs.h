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

#ifndef CONTROL_GLYPHS_H
#define CONTROL_GLYPHS_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CONTROL_GLYPH_LEFT,
  CONTROL_GLYPH_RIGHT,
  CONTROL_GLYPH_UP,
  CONTROL_GLYPH_DOWN,
  CONTROL_GLYPH_VERTICAL,
  CONTROL_GLYPH_HORIZONTAL,
  CONTROL_GLYPH_BACK,
  CONTROL_GLYPH_OK,
  CONTROL_GLYPH_CHECK,
  CONTROL_GLYPH_SAVE,
  CONTROL_GLYPH_PLAY,
  CONTROL_GLYPH_PAUSE,
  CONTROL_GLYPH_STOP,
  CONTROL_GLYPH_PREVIOUS,
  CONTROL_GLYPH_NEXT,
  CONTROL_GLYPH_REWIND,
  CONTROL_GLYPH_FORWARD,
  CONTROL_GLYPH_RECORD,
  CONTROL_GLYPH_EJECT,
  CONTROL_GLYPH_REPEAT,
  CONTROL_GLYPH_SHUFFLE,
  CONTROL_GLYPH_SHIFT,
  CONTROL_GLYPH_BACKSPACE,
  CONTROL_GLYPH_ENTER,
  CONTROL_GLYPH_SPACE,
  CONTROL_GLYPH_RAW,
  CONTROL_GLYPH_RADIO,
  CONTROL_GLYPH_INFO,
  CONTROL_GLYPH_GRID,
  CONTROL_GLYPH_COUNT
} control_glyph_t;

const lv_image_dsc_t *control_glyph_get(control_glyph_t glyph, int size);

#ifdef __cplusplus
}
#endif
#endif
