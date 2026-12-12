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

#ifndef MIC_RECORDING_CAPTURE_H
#define MIC_RECORDING_CAPTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*mic_recording_capture_cancel_cb_t)(void *context);
typedef void (*mic_recording_capture_level_cb_t)(int32_t peak, int32_t rms, void *context);

// Call from a worker. Cancellation retains partial PCM; return waits for owned I2S cleanup.
esp_err_t mic_recording_capture_run(const void *owner,
                                    int16_t *pcm,
                                    size_t capacity,
                                    int32_t target,
                                    mic_recording_capture_cancel_cb_t cancel,
                                    mic_recording_capture_level_cb_t level,
                                    void *context,
                                    size_t *out_captured);

#ifdef __cplusplus
}
#endif
#endif
