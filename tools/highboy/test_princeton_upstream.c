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

#define FLIPPER_SUBGHZ_PLATFORM_IMPL
#include "flipper_subghz.h"
#include "flipper_subghz_compat.h"
/* Reconstructed by reversing the recorded local patch, then checked against the
 * original upstream SHA256. Its exported symbols are isolated by the runner. */
#include "princeton_reference.c"

typedef struct {
  const int32_t *pulses;
  size_t count;
  uint64_t key;
  unsigned bits;
  bool found;
} princeton_reference_job_t;

static void reference_found(SubGhzProtocolDecoderBase *base, void *context) {
  princeton_reference_job_t *job = context;
  SubGhzProtocolDecoderPrinceton *instance = (SubGhzProtocolDecoderPrinceton *)base;
  job->key = instance->generic.data;
  job->bits = instance->generic.data_count_bit;
  job->found = true;
}

static esp_err_t reference_decode(void *context) {
  princeton_reference_job_t *job = context;
  void *decoder = subghz_protocol_decoder_princeton_alloc(NULL);
  if (decoder == NULL) return ESP_ERR_NO_MEM;
  subghz_protocol_decoder_princeton_reset(decoder);
  subghz_protocol_decoder_base_set_decoder_callback(decoder, reference_found, job);
  for (size_t i = 0; i < job->count && !job->found; ++i) {
    int64_t pulse = job->pulses[i];
    subghz_protocol_decoder_princeton_feed(decoder, pulse > 0,
                                           (uint32_t)(pulse > 0 ? pulse : -pulse));
  }
  subghz_protocol_decoder_common_free(decoder);
  return job->found ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t test_princeton_upstream_decode(const int32_t *pulses, size_t count,
                                         uint64_t *out_key, unsigned *out_bits) {
  princeton_reference_job_t job = {.pulses = pulses, .count = count};
  esp_err_t error = flipper_subghz_guard(reference_decode, &job);
  *out_key = job.key;
  *out_bits = job.bits;
  return error;
}
