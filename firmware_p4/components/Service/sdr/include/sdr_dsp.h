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

#ifndef SDR_DSP_H
#define SDR_DSP_H
#include <stdint.h>
#include <stddef.h>
#define SDR_FFT_SIZE      512U
#define SDR_BINS          256U
#define SDR_AUDIO_RATE    24000U
#define SDR_AUDIO_TAPS    81U
#define SDR_AUDIO_MAX     1024U
#define SDR_MODE_SPECTRUM 0U
#define SDR_MODE_WFM      1U
#define SDR_MODE_NFM      2U
#define SDR_MODE_AM       3U
#define SDR_MODE_COUNT    4U
#ifdef __cplusplus
extern "C" {
#endif
// Caller owns this bulk state (PSRAM on P4); no global DSP state.
typedef struct {
  float real[SDR_FFT_SIZE], imag[SDR_FFT_SIZE], window[SDR_FFT_SIZE];
  float wr[SDR_FFT_SIZE / 2], wi[SDR_FFT_SIZE / 2], average[SDR_BINS];
  float audio_fir[SDR_AUDIO_TAPS], audio_history[SDR_AUDIO_TAPS];
  float previous_i, previous_q, dc_i, dc_q, audio_dc, deemphasis, agc;
  float if_i[4], if_q[4];
  unsigned audio_head, audio_phase;
  int mode;
} sdr_dsp_t;
void sdr_dsp_init(sdr_dsp_t *d, int mode);
void sdr_dsp_spectrum(sdr_dsp_t *d, const uint8_t *iq, int16_t out_db[SDR_BINS]);
size_t sdr_dsp_audio(sdr_dsp_t *d, const uint8_t *iq, size_t bytes, int16_t *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
