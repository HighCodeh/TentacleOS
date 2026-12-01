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

#include "sdr_fft.h"
#include <math.h>
#define FFT_PI        3.14159265358979323846f
#define IQ_FULL_SCALE 128.0f
#define FFT_FLOOR_DB  (-100.0f)
void sdr_fft_compute(const uint8_t *iq, float *workspace, int8_t *out_dbfs) {
  float mean_i = 0, mean_q = 0;
  for (uint32_t i = 0; i < SDR_FFT_SIZE; ++i) {
    mean_i += iq[2 * i];
    mean_q += iq[2 * i + 1];
  }
  mean_i /= SDR_FFT_SIZE;
  mean_q /= SDR_FFT_SIZE;
  for (uint32_t i = 0, j = 0; i < SDR_FFT_SIZE; ++i) {
    float window = 0.5f - 0.5f * cosf(2 * FFT_PI * i / SDR_FFT_SIZE);
    workspace[2 * j] = (iq[2 * i] - mean_i) * window / IQ_FULL_SCALE;
    workspace[2 * j + 1] = (iq[2 * i + 1] - mean_q) * window / IQ_FULL_SCALE;
    uint32_t bit = SDR_FFT_SIZE / 2;
    while (j & bit) {
      j ^= bit;
      bit >>= 1;
    }
    j ^= bit;
  }
  for (uint32_t size = 2; size <= SDR_FFT_SIZE; size <<= 1) {
    for (uint32_t j = 0; j < size / 2; ++j) {
      float angle = -2 * FFT_PI * j / size;
      float wr = cosf(angle), wi = sinf(angle);
      for (uint32_t k = j; k < SDR_FFT_SIZE; k += size) {
        uint32_t a = 2 * k, b = 2 * (k + size / 2);
        float tr = wr * workspace[b] - wi * workspace[b + 1];
        float ti = wr * workspace[b + 1] + wi * workspace[b];
        workspace[b] = workspace[a] - tr;
        workspace[b + 1] = workspace[a + 1] - ti;
        workspace[a] += tr;
        workspace[a + 1] += ti;
      }
    }
  }
  const float scale = (SDR_FFT_SIZE / 2.0f) * (SDR_FFT_SIZE / 2.0f);
  for (uint32_t i = 0; i < SDR_FFT_BINS; ++i) {
    float peak = 0;
    for (uint32_t j = 0; j < 2; ++j) {
      uint32_t k = 2 * ((2 * i + j + SDR_FFT_SIZE / 2) % SDR_FFT_SIZE);
      float power = workspace[k] * workspace[k] + workspace[k + 1] * workspace[k + 1];
      if (power > peak)
        peak = power;
    }
    float db = peak > 0 ? 10.0f * log10f(peak / scale) : FFT_FLOOR_DB;
    if (db < FFT_FLOOR_DB)
      db = FFT_FLOOR_DB;
    if (db > 0)
      db = 0;
    out_dbfs[i] = (int8_t)lroundf(db);
  }
}
