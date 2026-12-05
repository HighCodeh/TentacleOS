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

#include "sdr_dsp.h"
#include <math.h>
#include <string.h>
#define PI_F             3.14159265358979323846f
#define IQ_CENTER        127.5f
#define AUDIO_DECIMATION 10U
#define AUDIO_CUTOFF     7500.0f
#define INPUT_AUDIO_RATE 240000.0f
#define PCM_SCALE        23000.0f
#define MIN_POWER        1e-12f
void sdr_dsp_init(sdr_dsp_t *d, int mode) {
  memset(d, 0, sizeof(*d));
  d->mode = mode;
  d->agc = 0.1f;
  for (unsigned i = 0; i < SDR_FFT_SIZE; i++)
    d->window[i] = 0.5f - 0.5f * cosf(2 * PI_F * i / SDR_FFT_SIZE);
  for (unsigned i = 0; i < SDR_FFT_SIZE / 2; i++) {
    float a = -2 * PI_F * i / SDR_FFT_SIZE;
    d->wr[i] = cosf(a);
    d->wi[i] = sinf(a);
  }
  float sum = 0;
  for (unsigned i = 0; i < SDR_AUDIO_TAPS; i++) {
    int n = (int)i - (int)(SDR_AUDIO_TAPS / 2);
    float cutoff = AUDIO_CUTOFF / INPUT_AUDIO_RATE;
    float value = n ? sinf(2 * PI_F * cutoff * n) / (PI_F * n) : 2 * cutoff;
    value *= 0.54f - 0.46f * cosf(2 * PI_F * i / (SDR_AUDIO_TAPS - 1));
    d->audio_fir[i] = value;
    sum += value;
  }
  for (unsigned i = 0; i < SDR_AUDIO_TAPS; i++)
    d->audio_fir[i] /= sum;
}
void sdr_dsp_spectrum(sdr_dsp_t *d, const uint8_t *iq, int16_t out[SDR_BINS]) {
  float mean_i = 0, mean_q = 0;
  for (unsigned i = 0; i < SDR_FFT_SIZE; i++) {
    mean_i += iq[2 * i];
    mean_q += iq[2 * i + 1];
  }
  mean_i /= SDR_FFT_SIZE;
  mean_q /= SDR_FFT_SIZE;
  for (unsigned i = 0; i < SDR_FFT_SIZE; i++) {
    unsigned reversed = 0, n = i;
    for (unsigned bit = 0; bit < 9; bit++) {
      reversed = (reversed << 1) | (n & 1);
      n >>= 1;
    }
    d->real[reversed] = (iq[2 * i] - mean_i) * d->window[i];
    d->imag[reversed] = (iq[2 * i + 1] - mean_q) * d->window[i];
  }
  for (unsigned size = 2; size <= SDR_FFT_SIZE; size *= 2) {
    unsigned half = size / 2, stride = SDR_FFT_SIZE / size;
    for (unsigned base = 0; base < SDR_FFT_SIZE; base += size)
      for (unsigned k = 0; k < half; k++) {
        unsigned a = base + k, b = a + half, t = k * stride;
        float re = d->real[b] * d->wr[t] - d->imag[b] * d->wi[t];
        float im = d->real[b] * d->wi[t] + d->imag[b] * d->wr[t];
        d->real[b] = d->real[a] - re;
        d->imag[b] = d->imag[a] - im;
        d->real[a] += re;
        d->imag[a] += im;
      }
  }
  const float norm = IQ_CENTER * (SDR_FFT_SIZE / 2);
  for (unsigned i = 0; i < SDR_BINS; i++) {
    float peak = 0;
    for (unsigned k = 0; k < 2; k++) {
      unsigned j = (2 * i + k + SDR_FFT_SIZE / 2) % SDR_FFT_SIZE;
      float power = (d->real[j] * d->real[j] + d->imag[j] * d->imag[j]) / (norm * norm);
      if (power > peak)
        peak = power;
    }
    d->average[i] = d->average[i] == 0 ? peak : 0.65f * d->average[i] + 0.35f * peak;
    float db = 10 * log10f(fmaxf(MIN_POWER, d->average[i]));
    if (db > 0)
      db = 0;
    if (db < -120)
      db = -120;
    out[i] = (int16_t)lroundf(db * 10);
  }
}
size_t sdr_dsp_audio(sdr_dsp_t *d, const uint8_t *iq, size_t bytes, int16_t *out, size_t capacity) {
  size_t count = 0;
  for (size_t n = 0; n + 1 < bytes; n += 2) {
    float i = (iq[n] - IQ_CENTER) / IQ_CENTER, q = (iq[n + 1] - IQ_CENTER) / IQ_CENTER;
    d->dc_i += 0.00005f * (i - d->dc_i);
    d->dc_q += 0.00005f * (q - d->dc_q);
    i -= d->dc_i;
    q -= d->dc_q;
    if (d->mode != SDR_MODE_WFM) {
      const float alpha = 0.26f;
      for (unsigned p = 0; p < 4; p++) {
        d->if_i[p] += alpha * (i - d->if_i[p]);
        d->if_q[p] += alpha * (q - d->if_q[p]);
        i = d->if_i[p];
        q = d->if_q[p];
      }
    }
    float sample;
    if (d->mode == SDR_MODE_AM) {
      float amplitude = sqrtf(i * i + q * q);
      d->agc += 0.0002f * (amplitude - d->agc);
      sample = amplitude / fmaxf(d->agc, 0.01f) * 0.4f;
    } else {
      float real = i * d->previous_i + q * d->previous_q,
            imag = q * d->previous_i - i * d->previous_q;
      float deviation = d->mode == SDR_MODE_WFM ? 75000.0f : 5000.0f;
      sample = atan2f(imag, real) * INPUT_AUDIO_RATE / (2 * PI_F * deviation);
    }
    d->previous_i = i;
    d->previous_q = q;
    d->audio_dc += 0.001f * (sample - d->audio_dc);
    sample -= d->audio_dc;
    if (d->mode == SDR_MODE_WFM) {
      d->deemphasis += 0.08f * (sample - d->deemphasis);
      sample = d->deemphasis;
    }
    d->audio_history[d->audio_head] = sample;
    d->audio_head = (d->audio_head + 1) % SDR_AUDIO_TAPS;
    if (++d->audio_phase == AUDIO_DECIMATION) {
      d->audio_phase = 0;
      float value = 0;
      for (unsigned k = 0; k < SDR_AUDIO_TAPS; k++)
        value += d->audio_history[(d->audio_head + k) % SDR_AUDIO_TAPS] * d->audio_fir[k];
      value *= PCM_SCALE;
      if (value > 32767)
        value = 32767;
      if (value < -32768)
        value = -32768;
      if (count < capacity)
        out[count++] = (int16_t)value;
    }
  }
  return count;
}
