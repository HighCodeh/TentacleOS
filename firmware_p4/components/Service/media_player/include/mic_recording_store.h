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

#ifndef MIC_RECORDING_STORE_H
#define MIC_RECORDING_STORE_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MIC_RECORDING_STORE_PATH_SIZE 80U

// Worker-only; reserves a new rec_NNN.wav and never replaces an existing file.
esp_err_t
mic_recording_store_save(const int16_t *pcm, size_t count, char *out_path, size_t path_capacity);

#ifdef __cplusplus
}
#endif
#endif
