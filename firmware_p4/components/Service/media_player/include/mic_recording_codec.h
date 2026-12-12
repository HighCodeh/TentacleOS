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

#ifndef MIC_RECORDING_CODEC_H
#define MIC_RECORDING_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MIC_RECORDING_CODEC_RATE            16000U
#define MIC_RECORDING_CODEC_MAX_SAMPLES     (MIC_RECORDING_CODEC_RATE * 5U)
#define MIC_RECORDING_CODEC_WAV_HEADER_SIZE 44U
#define MIC_RECORDING_CODEC_TARGET_MIN      16000
#define MIC_RECORDING_CODEC_TARGET_MAX      33000

esp_err_t mic_recording_codec_normalize(int16_t *pcm, size_t count, int32_t target);
esp_err_t mic_recording_codec_wav_header(uint8_t *out_header, size_t capacity, size_t count);

#ifdef __cplusplus
}
#endif
#endif
