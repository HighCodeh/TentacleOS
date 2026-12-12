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

#include "audio_spectrum_math.h"

#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>
#include "esp_dsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define BIN_LO         2
#define BIN_HI         200
#define GMAX_FLOOR     6000.0f
#define NOISE_GATE     4000.0f
#define GMAX_DECAY     0.95f
#define CLIP_SAMPLE    32000
#define PEAK_DB_FLOOR  (-60.0f)
#define PCM_FULL_SCALE 32768.0f
#define DB_SCALE       20.0f
#define BIN_ROUND      0.5f
#define COMPLEX_STRIDE 2

struct audio_spectrum_math {
  float y[COMPLEX_STRIDE * AUDIO_SPECTRUM_MATH_SAMPLES];
  float window[AUDIO_SPECTRUM_MATH_SAMPLES];
  uint16_t low[AUDIO_SPECTRUM_MATH_BANDS];
  uint16_t high[AUDIO_SPECTRUM_MATH_BANDS];
  float maximum;
};
static atomic_flag s_init_busy = ATOMIC_FLAG_INIT;
static const char *TAG = "AUDIO_SPECTRUM_MATH";

esp_err_t audio_spectrum_math_create(audio_spectrum_math_t **out_context) {
  if (out_context == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_context = NULL;
  esp_err_t error = ESP_ERR_NO_MEM;
  audio_spectrum_math_t *context =
      heap_caps_calloc(1, sizeof(*context), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (context == NULL) {
    ESP_LOGE(TAG, "Cannot allocate FFT workspace in PSRAM");
    goto cleanup;
  }
  if (atomic_flag_test_and_set(&s_init_busy)) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  error = dsps_fft2r_init_fc32(NULL, CONFIG_DSP_MAX_FFT_SIZE);
  atomic_flag_clear(&s_init_busy);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "FFT initialization failed: %s", esp_err_to_name(error));
    goto cleanup;
  }
  dsps_wind_hann_f32(context->window, AUDIO_SPECTRUM_MATH_SAMPLES);
  context->maximum = GMAX_FLOOR;
  for (uint16_t i = 0; i < AUDIO_SPECTRUM_MATH_BANDS; i++) {
    context->low[i] =
        (uint16_t)(BIN_LO * powf((float)BIN_HI / BIN_LO, (float)i / AUDIO_SPECTRUM_MATH_BANDS) +
                   BIN_ROUND);
    context->high[i] = (uint16_t)(BIN_LO * powf((float)BIN_HI / BIN_LO,
                                                (float)(i + 1) / AUDIO_SPECTRUM_MATH_BANDS) +
                                  BIN_ROUND);
    if (context->high[i] <= context->low[i])
      context->high[i] = context->low[i] + 1;
    if (context->high[i] > AUDIO_SPECTRUM_MATH_SAMPLES / COMPLEX_STRIDE)
      context->high[i] = AUDIO_SPECTRUM_MATH_SAMPLES / COMPLEX_STRIDE;
  }
  *out_context = context;
  return ESP_OK;
cleanup:
  free(context);
  return error;
}

esp_err_t audio_spectrum_math_process(audio_spectrum_math_t *context,
                                      const int16_t *samples,
                                      audio_spectrum_math_frame_t *out_frame) {
  if (context == NULL || samples == NULL || out_frame == NULL)
    return ESP_ERR_INVALID_ARG;
  audio_spectrum_math_frame_t frame = {0};
  int32_t peak = 0;
  for (uint16_t i = 0; i < AUDIO_SPECTRUM_MATH_SAMPLES; i++) {
    int32_t amplitude = samples[i] < 0 ? -(int32_t)samples[i] : samples[i];
    if (amplitude > peak)
      peak = amplitude;
    context->y[COMPLEX_STRIDE * i] = samples[i] * context->window[i];
    context->y[COMPLEX_STRIDE * i + 1] = 0;
  }
  frame.peak_db = peak > 0 ? DB_SCALE * log10f(peak / PCM_FULL_SCALE) : PEAK_DB_FLOOR;
  if (frame.peak_db < PEAK_DB_FLOOR)
    frame.peak_db = PEAK_DB_FLOOR;
  frame.is_clipped = peak >= CLIP_SAMPLE;
  esp_err_t error = dsps_fft2r_fc32(context->y, AUDIO_SPECTRUM_MATH_SAMPLES);
  if (error != ESP_OK)
    return error;
  error = dsps_bit_rev_fc32(context->y, AUDIO_SPECTRUM_MATH_SAMPLES);
  if (error != ESP_OK)
    return error;
  error = dsps_cplx2reC_fc32(context->y, AUDIO_SPECTRUM_MATH_SAMPLES);
  if (error != ESP_OK)
    return error;
  float maximum = 1;
  for (uint16_t band = 0; band < AUDIO_SPECTRUM_MATH_BANDS; band++) {
    float power = 0;
    for (uint16_t bin = context->low[band]; bin < context->high[band]; bin++) {
      float real = context->y[COMPLEX_STRIDE * bin];
      float imaginary = context->y[COMPLEX_STRIDE * bin + 1];
      power += real * real + imaginary * imaginary;
    }
    frame.bands[band] = sqrtf(power / (context->high[band] - context->low[band]));
    if (frame.bands[band] > maximum)
      maximum = frame.bands[band];
  }
  context->maximum *= GMAX_DECAY;
  if (maximum > context->maximum)
    context->maximum = maximum;
  if (context->maximum < GMAX_FLOOR)
    context->maximum = GMAX_FLOOR;
  for (uint16_t band = 0; band < AUDIO_SPECTRUM_MATH_BANDS; band++) {
    float normalized = maximum < NOISE_GATE ? 0 : frame.bands[band] / context->maximum;
    frame.bands[band] = sqrtf(fminf(normalized, 1));
  }
  *out_frame = frame;
  return ESP_OK;
}

void audio_spectrum_math_destroy(audio_spectrum_math_t *context) {
  free(context);
}
