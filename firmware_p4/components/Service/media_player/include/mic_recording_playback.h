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

#ifndef MIC_RECORDING_PLAYBACK_H
#define MIC_RECORDING_PLAYBACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*mic_recording_playback_cancel_cb_t)(void *context);
typedef void (*mic_recording_playback_progress_cb_t)(size_t position,
                                                     uint32_t repeats,
                                                     void *context);

// Worker-only. PCM remains immutable until return, including checked speaker cleanup.
esp_err_t mic_recording_playback_run(const int16_t *pcm,
                                     size_t count,
                                     bool is_looping,
                                     mic_recording_playback_cancel_cb_t cancel,
                                     mic_recording_playback_progress_cb_t progress,
                                     void *context);

#ifdef __cplusplus
}
#endif
#endif
