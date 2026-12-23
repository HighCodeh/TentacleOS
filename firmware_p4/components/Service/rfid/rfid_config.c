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

#include "rfid_config.h"

#include <stdio.h>

#include "esp_log.h"

#include "protocols/rfid_protocol_internal.h"

#define POWER_US                8000U
#define FIRST_GAP_US            (55U * RFID_CARRIER_CYCLE_US)
#define ZERO_ON_US              (18U * RFID_CARRIER_CYCLE_US)
#define ZERO_OFF_US             (23U * RFID_CARRIER_CYCLE_US)
#define ONE_US                  (32U * RFID_CARRIER_CYCLE_US)
#define REPLY_FIELD_US          31000U
#define RESPONSE_START_LIMIT_US 15000U
#define PROCESSING_GAP_US       580U
#define FIXED_PULSES            3U
#define REGULAR_DELAY_DIVISOR   4U
#define RF40_RATE               40U
#define RF40_DELAY_US           (8U * RFID_CARRIER_CYCLE_US)
#define HALF_CLOCKS             2U
#define JITTER_DIVISOR          4U
#define HALF_PHASE              1U
#define BIPHASE                 2U
#define PREAMBLE                0x0AU
#define PREAMBLE_BITS           8U
#define BYTE_BITS               8U
#define ROW_BITS                (BYTE_BITS + 1U)
#define ROW_COUNT               4U
#define COLUMN_START            (PREAMBLE_BITS + ROW_COUNT * ROW_BITS)
#define STOP_BIT                (COLUMN_START + BYTE_BITS)
#define CONFIG_RATE_MASK        0x3FU
#define CONFIG_CODING_MASK      0x3C0U
#define CONFIG_DELAY_SHIFT      12U
#define CONFIG_DELAY_MASK       3U
#define CONFIG_LAST_MASK        15U
#define CONFIG_LAST_MAX         13U
#define LAST_WORD_TEXT_SIZE     8U
#define CONFIG_ALLOWED                                                                 \
  (CONFIG_RATE_MASK | CONFIG_CODING_MASK | (CONFIG_DELAY_MASK << CONFIG_DELAY_SHIFT) | \
   (CONFIG_LAST_MASK << RFID_EM4305_MAXBLOCK_SHIFT) | RFID_EM4305_WRITE_LOGIN_REQ |    \
   RFID_EM4305_DISABLE_ALLOWED | RFID_EM4305_READER_TALK_FIRST | RFID_EM4305_PIGEON)

static const char *TAG = "RFID_CONFIG";
static const uint8_t s_rates[] = {8, 16, 32, 40, 64};
_Static_assert(RFID_COUNT_OF(s_rates) == RFID_CONFIG_RATE_COUNT, "Rate profile count");

static unsigned pulse_halves(const rfid_config_candidate_t *candidate,
                             unsigned phase,
                             unsigned half_us,
                             unsigned delay_us,
                             bool level,
                             uint32_t width);
static void receive_half(rfid_config_decoder_t *decoder,
                         rfid_config_candidate_t *candidate,
                         unsigned rate,
                         unsigned phase,
                         unsigned delay,
                         bool level);
static bool accept_bit(rfid_config_candidate_t *candidate, bool value);
static bool matches_profile(uint32_t word, unsigned rate, unsigned delay, bool is_biphase);

bool rfid_config_supports_rate(unsigned rate) {
  for (size_t i = 0; i < RFID_COUNT_OF(s_rates); i++) {
    if (s_rates[i] == rate)
      return true;
  }
  return false;
}

esp_err_t rfid_config_request(lf_rfid_rmt_pulse_t *out_pulses, size_t capacity, size_t *out_count) {
  return rfid_config_request_word(4, out_pulses, capacity, out_count);
}

esp_err_t rfid_config_request_word(uint8_t address,
                                   lf_rfid_rmt_pulse_t *out_pulses,
                                   size_t capacity,
                                   size_t *out_count) {
  // EM4205/4305 DS v5, tables 11a/b. The address field is LSB first.
  if (address >= RFID_EM4305_WORD_COUNT)
    return ESP_ERR_INVALID_ARG;
  bool request[] = {0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
  bool parity = false;
  for (unsigned bit = 0; bit < 4U; bit++) {
    request[5U + bit] = (address >> bit) & 1U;
    parity ^= request[5U + bit];
  }
  request[11] = parity;
  if (out_count == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;
  if (out_pulses == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t required = FIXED_PULSES + RFID_COUNT_OF(request);
  for (size_t i = 0; i < RFID_COUNT_OF(request); i++) {
    if (!request[i])
      required++;
  }
  if (capacity < required)
    return ESP_ERR_INVALID_SIZE;
  size_t used = 0;
  out_pulses[used++] = (lf_rfid_rmt_pulse_t){.level = true, .duration_us = POWER_US};
  out_pulses[used++] = (lf_rfid_rmt_pulse_t){.level = false, .duration_us = FIRST_GAP_US};
  for (size_t i = 0; i < RFID_COUNT_OF(request); i++) {
    out_pulses[used++] =
        (lf_rfid_rmt_pulse_t){.level = true, .duration_us = request[i] ? ONE_US : ZERO_ON_US};
    if (!request[i]) {
      out_pulses[used++] = (lf_rfid_rmt_pulse_t){.level = false, .duration_us = ZERO_OFF_US};
    }
  }
  out_pulses[used++] = (lf_rfid_rmt_pulse_t){.level = true, .duration_us = REPLY_FIELD_US};
  *out_count = used;
  return ESP_OK;
}

void rfid_config_decoder_accept_any_word(rfid_config_decoder_t *decoder) {
  if (decoder)
    decoder->any_word = true;
}

esp_err_t rfid_config_word(const rfid_config_decoder_t *decoder, uint32_t *out_word) {
  if (!decoder || !out_word)
    return ESP_ERR_INVALID_ARG;
  if (!decoder->any_word || !decoder->has_response || decoder->is_ambiguous) {
    return ESP_ERR_INVALID_RESPONSE;
  }
  *out_word = decoder->accepted;
  return ESP_OK;
}

esp_err_t
rfid_config_feed(rfid_config_decoder_t *decoder, const lf_rfid_rmt_pulse_t *pulses, size_t count) {
  if (decoder == NULL || (count && pulses == NULL))
    return ESP_ERR_INVALID_ARG;
  for (size_t i = 0; i < count; i++) {
    uint32_t width = pulses[i].duration_us;
    bool level = pulses[i].level;
    if (!width || width > UINT32_MAX - decoder->elapsed_us)
      return ESP_ERR_INVALID_RESPONSE;
    decoder->elapsed_us += width;
    bool can_be_gap = width >= PROCESSING_GAP_US;
    if (!can_be_gap && decoder->has_level && decoder->last_level == level) {
      return ESP_ERR_INVALID_RESPONSE;
    }
    decoder->last_level = level;
    decoder->has_level = !can_be_gap;
    for (unsigned profile = 0; profile < RFID_CONFIG_RATE_COUNT; profile++) {
      unsigned rate = s_rates[profile];
      unsigned half_us = rate * RFID_CARRIER_CYCLE_US / HALF_CLOCKS;
      unsigned step = rate == RF40_RATE ? RF40_DELAY_US : half_us / REGULAR_DELAY_DIVISOR;
      for (unsigned delay = 0; delay < RFID_CONFIG_DELAYS; delay++) {
        for (unsigned phase = 0; phase < RFID_CONFIG_PHASES; phase++) {
          rfid_config_candidate_t *candidate = &decoder->candidates[profile][delay][phase];
          if (candidate->is_invalid && !can_be_gap)
            continue;
          if (!candidate->bit && decoder->elapsed_us > RESPONSE_START_LIMIT_US)
            continue;
          unsigned halves = pulse_halves(candidate, phase, half_us, delay * step, level, width);
          // A delayed RF/64 interval can outlast the processing pause.
          if (can_be_gap && (!halves || !candidate->bit || candidate->is_invalid)) {
            *candidate = (rfid_config_candidate_t){0};
            continue;
          }
          if (!halves)
            candidate->is_invalid = true;
          for (unsigned j = 0; j < halves && !candidate->is_invalid; j++) {
            receive_half(decoder, candidate, rate, phase, delay, level);
          }
        }
      }
    }
  }
  return ESP_OK;
}

esp_err_t
rfid_config_describe(const rfid_config_decoder_t *decoder, char *out_text, size_t capacity) {
  if (!out_text || !capacity)
    return ESP_ERR_INVALID_ARG;
  out_text[0] = '\0';
  if (!decoder)
    return ESP_ERR_INVALID_ARG;
  if (!decoder->has_response || decoder->is_ambiguous) {
    ESP_LOGD(TAG, "No unambiguous public configuration reply");
    return ESP_ERR_INVALID_RESPONSE;
  }
  uint32_t word = decoder->accepted;
  bool is_biphase = (word & CONFIG_CODING_MASK) == RFID_EM4305_MODULATION_BIPHASE;
  unsigned last = (word >> RFID_EM4305_MAXBLOCK_SHIFT) & CONFIG_LAST_MASK;
  char last_word[LAST_WORD_TEXT_SIZE] = "Ignored";
  if (!(word & RFID_EM4305_PIGEON))
    snprintf(last_word, sizeof(last_word), "%u", last);
  int length = snprintf(out_text,
                        capacity,
                        "EM4305  Word 4\nReply parity  OK\nCoding  %s\nRate  RF/%u"
                        "\nDelay code  %u\nLast word  %s\nReader first  %s\nPigeon mode  %s"
                        "\nWrite login  %s\nWord locks  Unknown\nNo writes issued",
                        is_biphase ? "Biphase" : "Manchester",
                        (unsigned)RFID_EM4305_GET_BITRATE(word),
                        (unsigned)((word >> CONFIG_DELAY_SHIFT) & CONFIG_DELAY_MASK),
                        last_word,
                        (word & RFID_EM4305_READER_TALK_FIRST) ? "Yes" : "No",
                        (word & RFID_EM4305_PIGEON) ? "Yes" : "No",
                        (word & RFID_EM4305_WRITE_LOGIN_REQ) ? "Required" : "Off");
  if (length > 0 && (size_t)length < capacity)
    return ESP_OK;
  out_text[0] = '\0';
  return ESP_ERR_INVALID_SIZE;
}

static unsigned pulse_halves(const rfid_config_candidate_t *candidate,
                             unsigned phase,
                             unsigned half_us,
                             unsigned delay_us,
                             bool level,
                             uint32_t width) {
  // Delayed ON lengthens the low interval. The preamble starts with a zero in both codes.
  bool is_low =
      candidate->bit || candidate->is_second ? level == candidate->zero : !(phase & HALF_PHASE);
  unsigned expected = is_low ? half_us + delay_us : half_us - delay_us;
  for (unsigned halves = 1; halves <= HALF_CLOCKS; halves++, expected += half_us) {
    unsigned delta = width > expected ? width - expected : expected - width;
    if (delta <= half_us / JITTER_DIVISOR)
      return halves;
  }
  return 0;
}

static void receive_half(rfid_config_decoder_t *decoder,
                         rfid_config_candidate_t *candidate,
                         unsigned rate,
                         unsigned phase,
                         unsigned delay,
                         bool level) {
  bool is_biphase = (phase & BIPHASE) != 0;
  // A quiet first half can merge with the processing pause on the demodulator.
  if (!candidate->bit && !candidate->is_second) {
    candidate->is_second = (phase & HALF_PHASE) != 0;
    candidate->zero = candidate->is_second ? !level : level;
    candidate->first = candidate->zero;
  }
  if (!candidate->is_second) {
    if (is_biphase && candidate->bit && candidate->first == level)
      candidate->is_invalid = true;
    candidate->first = level;
    candidate->is_second = true;
    return;
  }
  bool same = candidate->first == level;
  bool value = is_biphase ? same : candidate->first != candidate->zero;
  candidate->is_second = false;
  candidate->first = level;
  if ((!is_biphase && same) || !accept_bit(candidate, value)) {
    candidate->is_invalid = true;
    return;
  }
  if (candidate->bit++ != STOP_BIT)
    return;
  candidate->is_invalid = true;
  if ((!decoder->any_word && !matches_profile(candidate->word, rate, delay, is_biphase)) ||
      (decoder->any_word && decoder->has_response))
    return;
  if (decoder->has_response)
    decoder->is_ambiguous = true;
  decoder->has_response = true;
  decoder->accepted = candidate->word;
}

static bool accept_bit(rfid_config_candidate_t *candidate, bool value) {
  unsigned bit = candidate->bit;
  if (bit < PREAMBLE_BITS)
    return value == !!(PREAMBLE & (1U << (PREAMBLE_BITS - 1U - bit)));
  if (bit == STOP_BIT)
    return !value;
  if (bit >= COLUMN_START)
    return value == !!(candidate->columns & (1U << (bit - COLUMN_START)));
  unsigned column = (bit - PREAMBLE_BITS) % ROW_BITS;
  candidate->is_odd ^= value;
  if (column == BYTE_BITS)
    return !candidate->is_odd;
  if (value) {
    unsigned row = (bit - PREAMBLE_BITS) / ROW_BITS;
    candidate->word |= UINT32_C(1) << (row * BYTE_BITS + column);
    candidate->columns ^= 1U << column;
  }
  return true;
}

static bool matches_profile(uint32_t word, unsigned rate, unsigned delay, bool is_biphase) {
  /* A memory read returns arbitrary data; its framing still has a valid pulse candidate. */
  if (rate == 0)
    return false;
  unsigned last = (word >> RFID_EM4305_MAXBLOCK_SHIFT) & CONFIG_LAST_MASK;
  unsigned coding = is_biphase ? RFID_EM4305_MODULATION_BIPHASE : RFID_EM4305_MODULATION_MANCHESTER;
  unsigned code = (word >> CONFIG_DELAY_SHIFT) & CONFIG_DELAY_MASK;
  if ((code == CONFIG_DELAY_MASK ? 0U : code) != delay)
    return false;
  return !(word & ~CONFIG_ALLOWED) && (word & CONFIG_CODING_MASK) == coding &&
         RFID_EM4305_GET_BITRATE(word) == rate && last >= RFID_EM4305_FIRST_USER_BLOCK &&
         last <= CONFIG_LAST_MAX;
}
