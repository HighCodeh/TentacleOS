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

#include "mic_recording_codec.h"

#include <limits.h>
#include <string.h>

#include "esp_log.h"

#define GAIN_SCALE        256
#define MAX_GAIN          (64 * GAIN_SCALE)
#define PCM_BYTES         2U
#define WAV_RIFF_OVERHEAD 36U
#define WAV_FORMAT_SIZE   16U
#define WAV_FORMAT_PCM    1U
#define WAV_CHANNELS      1U
#define WAV_SAMPLE_BITS   16U

static const char *TAG = "MIC_RECORDING_CODEC";

static void write_u16(uint8_t *out, uint16_t value);
static void write_u32(uint8_t *out, uint32_t value);

esp_err_t mic_recording_codec_normalize(int16_t *pcm, size_t count, int32_t target) {
  if (pcm == NULL || count > MIC_RECORDING_CODEC_MAX_SAMPLES ||
      target < MIC_RECORDING_CODEC_TARGET_MIN || target > MIC_RECORDING_CODEC_TARGET_MAX) {
    ESP_LOGE(TAG, "Invalid recording normalization bounds");
    return ESP_ERR_INVALID_ARG;
  }
  int32_t peak = 1;
  for (size_t index = 0; index < count; index++) {
    int32_t magnitude = pcm[index] < 0 ? -(int32_t)pcm[index] : pcm[index];
    if (magnitude > peak)
      peak = magnitude;
  }
  int32_t gain = target * GAIN_SCALE / peak;
  if (gain < GAIN_SCALE)
    gain = GAIN_SCALE;
  if (gain > MAX_GAIN)
    gain = MAX_GAIN;
  for (size_t index = 0; index < count; index++) {
    int32_t value = ((int32_t)pcm[index] * gain) >> 8;
    if (value > INT16_MAX)
      value = INT16_MAX;
    else if (value < INT16_MIN)
      value = INT16_MIN;
    pcm[index] = (int16_t)value;
  }
  return ESP_OK;
}

esp_err_t mic_recording_codec_wav_header(uint8_t *out_header, size_t capacity, size_t count) {
  if (out_header == NULL || capacity < MIC_RECORDING_CODEC_WAV_HEADER_SIZE || count == 0 ||
      count > MIC_RECORDING_CODEC_MAX_SAMPLES) {
    ESP_LOGE(TAG, "Invalid recording WAV bounds");
    return ESP_ERR_INVALID_ARG;
  }
  uint32_t data_bytes = (uint32_t)count * PCM_BYTES;
  memset(out_header, 0, MIC_RECORDING_CODEC_WAV_HEADER_SIZE);
  memcpy(out_header, "RIFF", 4);
  write_u32(out_header + 4, WAV_RIFF_OVERHEAD + data_bytes);
  memcpy(out_header + 8, "WAVEfmt ", 8);
  write_u32(out_header + 16, WAV_FORMAT_SIZE);
  write_u16(out_header + 20, WAV_FORMAT_PCM);
  write_u16(out_header + 22, WAV_CHANNELS);
  write_u32(out_header + 24, MIC_RECORDING_CODEC_RATE);
  write_u32(out_header + 28, MIC_RECORDING_CODEC_RATE * PCM_BYTES);
  write_u16(out_header + 32, PCM_BYTES);
  write_u16(out_header + 34, WAV_SAMPLE_BITS);
  memcpy(out_header + 36, "data", 4);
  write_u32(out_header + 40, data_bytes);
  return ESP_OK;
}

static void write_u16(uint8_t *out, uint16_t value) {
  out[0] = (uint8_t)value;
  out[1] = (uint8_t)(value >> 8);
}

static void write_u32(uint8_t *out, uint32_t value) {
  write_u16(out, (uint16_t)value);
  write_u16(out + 2, (uint16_t)(value >> 16));
}
