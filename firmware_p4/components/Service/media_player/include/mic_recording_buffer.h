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

#ifndef MIC_RECORDING_BUFFER_H
#define MIC_RECORDING_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mic_recording_buffer mic_recording_buffer_t;

esp_err_t mic_recording_buffer_create(mic_recording_buffer_t **out_buffer);
// Controller serializes acquire/retire. Exactly one worker may hold the buffer.
esp_err_t mic_recording_buffer_acquire(mic_recording_buffer_t *buffer);
// Valid only while acquired; release exactly once after hardware/file cleanup.
int16_t *mic_recording_buffer_samples(mic_recording_buffer_t *buffer);
size_t mic_recording_buffer_count(const mic_recording_buffer_t *buffer);
esp_err_t mic_recording_buffer_set_count(mic_recording_buffer_t *buffer, size_t count);
bool mic_recording_buffer_is_retired(const mic_recording_buffer_t *buffer);
void mic_recording_buffer_release(mic_recording_buffer_t *buffer);
// Consumes the controller reference; never access it again after this call.
void mic_recording_buffer_retire(mic_recording_buffer_t *buffer);

#ifdef __cplusplus
}
#endif
#endif
