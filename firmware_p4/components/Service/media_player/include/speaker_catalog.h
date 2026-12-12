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

#ifndef SPEAKER_CATALOG_H
#define SPEAKER_CATALOG_H

#include <stdint.h>

#include "audio_i2s.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  const char *name;
  const audio_note_t *notes;
  uint16_t count;
  uint8_t tempo_pct;
} speaker_catalog_song_t;

typedef struct {
  const char *name;
  const speaker_catalog_song_t *songs;
  uint16_t count;
} speaker_catalog_category_t;

uint16_t speaker_catalog_count(void);
const speaker_catalog_category_t *speaker_catalog_category(uint16_t index);

#ifdef __cplusplus
}
#endif
#endif
