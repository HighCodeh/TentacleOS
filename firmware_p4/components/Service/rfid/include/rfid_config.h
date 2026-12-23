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

#ifndef RFID_CONFIG_H
#define RFID_CONFIG_H

#include "rfid_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_CONFIG_RATE_COUNT   5U
#define RFID_CONFIG_PHASES       4U
#define RFID_CONFIG_DELAYS       3U
#define RFID_CONFIG_MEMORY_WORDS 16U

typedef struct {
  uint32_t word;
  uint8_t columns;
  uint8_t bit;
  bool is_odd;
  bool is_second;
  bool first;
  bool zero;
  bool is_invalid;
} rfid_config_candidate_t;

typedef struct {
  rfid_config_candidate_t candidates[RFID_CONFIG_RATE_COUNT][RFID_CONFIG_DELAYS]
                                    [RFID_CONFIG_PHASES];
  uint32_t elapsed_us;
  uint32_t accepted;
  bool has_response;
  bool is_ambiguous;
  bool has_level;
  bool last_level;
  bool any_word;
} rfid_config_decoder_t;

/* EM4305 public and password-authenticated memory inquiries. */
bool rfid_config_supports_rate(unsigned rate);
esp_err_t rfid_config_request(lf_rfid_rmt_pulse_t *out_pulses, size_t capacity, size_t *out_count);
esp_err_t rfid_config_request_word(uint8_t address,
                                   lf_rfid_rmt_pulse_t *out_pulses,
                                   size_t capacity,
                                   size_t *out_count);
void rfid_config_decoder_accept_any_word(rfid_config_decoder_t *decoder);
esp_err_t rfid_config_word(const rfid_config_decoder_t *decoder, uint32_t *out_word);
esp_err_t
rfid_config_feed(rfid_config_decoder_t *decoder, const lf_rfid_rmt_pulse_t *pulses, size_t count);
esp_err_t
rfid_config_describe(const rfid_config_decoder_t *decoder, char *out_text, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
