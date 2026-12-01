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

#ifndef SDR_FFT_H
#define SDR_FFT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SDR_FFT_SIZE 512U
#define SDR_FFT_BINS (SDR_FFT_SIZE / 2U)
/* Caller owns PSRAM workspace, 2*N floats. Output is FFT-shifted peak dBFS. */
void sdr_fft_compute(const uint8_t *iq, float *workspace, int8_t *out_dbfs);
#ifdef __cplusplus
}
#endif
#endif
