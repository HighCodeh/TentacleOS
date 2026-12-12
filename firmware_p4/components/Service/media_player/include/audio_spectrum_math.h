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

#ifndef AUDIO_SPECTRUM_MATH_H
#define AUDIO_SPECTRUM_MATH_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_SPECTRUM_MATH_SAMPLES 512
#define AUDIO_SPECTRUM_MATH_BANDS   24
#define AUDIO_SPECTRUM_MATH_RATE    16000

typedef struct audio_spectrum_math audio_spectrum_math_t;
typedef struct {
  float bands[AUDIO_SPECTRUM_MATH_BANDS];
  float peak_db;
  bool is_clipped;
} audio_spectrum_math_frame_t;

esp_err_t audio_spectrum_math_create(audio_spectrum_math_t **out_context);
esp_err_t audio_spectrum_math_process(audio_spectrum_math_t *context,
                                      const int16_t *samples,
                                      audio_spectrum_math_frame_t *out_frame);
void audio_spectrum_math_destroy(audio_spectrum_math_t *context);

#ifdef __cplusplus
}
#endif
#endif
