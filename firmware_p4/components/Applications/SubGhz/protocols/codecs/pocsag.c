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

// POCSAG framing and message decoding adapted from Xtreme/Momentum contributors
// (GPLv3), XFW-0053_02022024, lib/subghz/protocols/pocsag.c.
// Modified for TentacleOS on 2026-12-24. See docs/SubGhz/codecs.md#credits.

#include "../subghz_codec.h"

#define POCSAG_SYNC_WORD           UINT32_C(0x7CD215D8)
#define POCSAG_IDLE_WORD           UINT32_C(0x7A89C197)
#define POCSAG_BCH_POLYNOMIAL      UINT32_C(0x769)
#define POCSAG_CODEWORD_BITS       32U
#define POCSAG_PAYLOAD_BITS        20U
#define POCSAG_MIN_PREAMBLE_BITS   24U
#define POCSAG_PREAMBLE_BITS       576U
#define POCSAG_CODEWORDS_PER_BATCH 8U
#define POCSAG_MESSAGE_CAPACITY    128U
#define POCSAG_UPLOAD_CAPACITY     4096U
#define POCSAG_BAUD_512            512U
#define POCSAG_BAUD_1200           1200U
#define POCSAG_BAUD_2400           2400U
#define POCSAG_TE_512              1950U
#define POCSAG_TE_1200             833U
#define POCSAG_TE_2400             410U
#define POCSAG_TOLERANCE_512       120U
#define POCSAG_TOLERANCE_1200      100U
#define POCSAG_TOLERANCE_2400      60U
#define POCSAG_FUNC_NUMERIC        0U
#define POCSAG_FUNC_ALERT1         1U
#define POCSAG_FUNC_ALERT2         2U
#define POCSAG_FUNC_ALPHANUM       3U

static const char *TAG __attribute__((unused)) = "SUBGHZ_POCSAG";

typedef struct {
  uint32_t baud;
  uint16_t te_us;
  uint16_t tolerance_us;
} subghz_pocsag_rate_t;

static const subghz_pocsag_rate_t RATES[] = {
    {.baud = POCSAG_BAUD_512, .te_us = POCSAG_TE_512, .tolerance_us = POCSAG_TOLERANCE_512},
    {.baud = POCSAG_BAUD_1200, .te_us = POCSAG_TE_1200, .tolerance_us = POCSAG_TOLERANCE_1200},
    {.baud = POCSAG_BAUD_2400, .te_us = POCSAG_TE_2400, .tolerance_us = POCSAG_TOLERANCE_2400},
};

typedef enum {
  POCSAG_PREAMBLE = 0,
  POCSAG_SEARCH_SYNC,
  POCSAG_CODEWORDS,
} subghz_pocsag_step_t;

typedef struct {
  subghz_codec_state_t base;
  uint32_t window;
  uint32_t codeword;
  uint32_t ric;
  uint16_t message_length;
  uint16_t preamble_count;
  uint8_t codeword_bits;
  uint8_t codeword_index;
  uint8_t character_bits;
  uint8_t character_data;
  uint8_t function;
  int8_t rate_index;
  subghz_pocsag_step_t step;
  bool has_previous_level;
  bool previous_level;
  bool has_address;
  bool message_done;
  char message[POCSAG_MESSAGE_CAPACITY];
} subghz_pocsag_rx_t;

typedef struct {
  subghz_codec_state_t base;
} subghz_pocsag_tx_t;

static void pocsag_reset(void *context) {
  subghz_pocsag_rx_t *rx = context;
  rx->window = 0;
  rx->codeword = 0;
  rx->ric = 0;
  rx->message_length = 0;
  rx->preamble_count = 0;
  rx->codeword_bits = 0;
  rx->codeword_index = 0;
  rx->character_bits = 0;
  rx->character_data = 0;
  rx->function = 0;
  rx->rate_index = -1;
  rx->step = POCSAG_PREAMBLE;
  rx->has_previous_level = false;
  rx->previous_level = false;
  rx->has_address = false;
  rx->message_done = false;
  rx->message[0] = '\0';
}

static bool pocsag_decode_run(int8_t rate_index, uint32_t duration, uint32_t *out_run) {
  if (rate_index < 0 || (size_t)rate_index >= SUBGHZ_COUNT_OF(RATES) || out_run == NULL)
    return false;
  const subghz_pocsag_rate_t *rate = &RATES[rate_index];
  uint32_t run = (duration + rate->te_us / 2U) / rate->te_us;
  if (run == 0 || run > POCSAG_CODEWORD_BITS ||
      DURATION_DIFF(duration, rate->te_us * run) > rate->tolerance_us * run)
    return false;
  *out_run = run;
  return true;
}

static int8_t pocsag_find_rate(uint32_t duration, uint32_t *out_run) {
  uint32_t best_error = UINT32_MAX;
  int8_t best_rate = -1;
  uint32_t best_run = 0;
  for (size_t index = 0; index < SUBGHZ_COUNT_OF(RATES); ++index) {
    uint32_t run = 0;
    if (!pocsag_decode_run((int8_t)index, duration, &run))
      continue;
    uint32_t error = DURATION_DIFF(duration, RATES[index].te_us * run);
    if (error < best_error) {
      best_error = error;
      best_rate = (int8_t)index;
      best_run = run;
    }
  }
  if (best_rate >= 0 && out_run != NULL)
    *out_run = best_run;
  return best_rate;
}

static void pocsag_append_message(subghz_pocsag_rx_t *rx, char value) {
  if (rx->message_length + 1U >= POCSAG_MESSAGE_CAPACITY)
    return;
  if ((unsigned char)value < 0x20U || (unsigned char)value > 0x7EU)
    value = '?';
  rx->message[rx->message_length++] = value;
  rx->message[rx->message_length] = '\0';
}

static bool pocsag_decode_alphanumeric(subghz_pocsag_rx_t *rx, uint32_t word) {
  uint32_t payload = (word >> 11U) & UINT32_C(0xFFFFF);
  for (uint8_t index = 0; index < POCSAG_PAYLOAD_BITS; ++index) {
    rx->character_data = (uint8_t)((rx->character_data << 1U) |
                                   ((payload >> (POCSAG_PAYLOAD_BITS - index - 1U)) & 1U));
    if (++rx->character_bits == 7U) {
      if (rx->character_data == 0)
        return false;
      pocsag_append_message(rx, (char)rx->character_data);
      rx->character_data = 0;
      rx->character_bits = 0;
    }
  }
  return true;
}

static void pocsag_decode_numeric(subghz_pocsag_rx_t *rx, uint32_t word) {
  static const char BCD_CHARS[] = "*U -)(";
  for (uint8_t index = 0; index < 5U; ++index) {
    uint8_t value = (uint8_t)((word >> (27U - index * 4U)) & 0xFU);
    value = (uint8_t)(((value & 0x5U) << 1U) | ((value & 0xAU) >> 1U));
    value = (uint8_t)(((value & 0x3U) << 2U) | ((value & 0xCU) >> 2U));
    pocsag_append_message(rx, value <= 9U ? (char)('0' + value) : BCD_CHARS[value - 10U]);
  }
}

static bool pocsag_decode_message_word(subghz_pocsag_rx_t *rx, uint32_t word) {
  switch (rx->function) {
    case POCSAG_FUNC_ALERT2:
    case POCSAG_FUNC_ALPHANUM:
      return pocsag_decode_alphanumeric(rx, word);
    case POCSAG_FUNC_NUMERIC:
      pocsag_decode_numeric(rx, word);
      return true;
    case POCSAG_FUNC_ALERT1:
    default:
      return false;
  }
}

static void pocsag_emit_message(subghz_pocsag_rx_t *rx) {
  if (!rx->has_address || rx->base.job == NULL)
    return;
  rx->base.frame.data = POCSAG_SYNC_WORD;
  rx->base.frame.data_count_bit = POCSAG_CODEWORD_BITS;
  rx->base.frame.serial = rx->ric;
  rx->base.frame.btn = rx->function;
  subghz_codec_emit(&rx->base);
}

static void pocsag_finish_message(subghz_pocsag_rx_t *rx) {
  if (rx->has_address && !rx->message_done) {
    pocsag_emit_message(rx);
    rx->message_done = true;
  }
}

static void pocsag_decode_address(subghz_pocsag_rx_t *rx, uint32_t word) {
  rx->ric = ((word >> 13U) << 3U) | (rx->codeword_index >> 1U);
  rx->function = (uint8_t)((word >> 11U) & 0x3U);
  rx->message_length = 0;
  rx->message[0] = '\0';
  rx->character_bits = 0;
  rx->character_data = 0;
  rx->message_done = false;
  rx->has_address = true;
}

static void pocsag_process_codeword(subghz_pocsag_rx_t *rx, uint32_t word) {
  if (word == POCSAG_SYNC_WORD) {
    rx->codeword_index = 0;
    rx->has_address = false;
    rx->message_done = false;
    rx->step = POCSAG_CODEWORDS;
    return;
  }
  if (word == POCSAG_IDLE_WORD) {
    if (rx->has_address)
      pocsag_finish_message(rx);
    if (rx->codeword_index < UINT8_MAX)
      ++rx->codeword_index;
    return;
  }
  if ((word & UINT32_C(0x80000000)) == 0) {
    if (rx->has_address)
      pocsag_finish_message(rx);
    pocsag_decode_address(rx, word);
  } else if (rx->has_address && !rx->message_done) {
    if (!pocsag_decode_message_word(rx, word)) {
      pocsag_finish_message(rx);
    }
  }
  if (rx->codeword_index < UINT8_MAX)
    ++rx->codeword_index;
}

static void pocsag_process_bit(subghz_pocsag_rx_t *rx, bool logical_bit) {
  if (rx->step == POCSAG_PREAMBLE) {
    if (!rx->has_previous_level || logical_bit != rx->previous_level) {
      if (rx->preamble_count < UINT16_MAX)
        ++rx->preamble_count;
    } else {
      rx->preamble_count = 0;
    }
    rx->previous_level = logical_bit;
    rx->has_previous_level = true;
    if (rx->preamble_count >= POCSAG_MIN_PREAMBLE_BITS) {
      rx->window = 0;
      rx->step = POCSAG_SEARCH_SYNC;
    }
    return;
  }
  if (rx->step == POCSAG_SEARCH_SYNC) {
    rx->window = (rx->window << 1U) | (logical_bit ? 1U : 0U);
    if (rx->window == POCSAG_SYNC_WORD) {
      rx->step = POCSAG_CODEWORDS;
      rx->codeword = 0;
      rx->codeword_bits = 0;
      rx->codeword_index = 0;
      rx->has_address = false;
    }
    return;
  }
  rx->codeword = (rx->codeword << 1U) | (logical_bit ? 1U : 0U);
  if (++rx->codeword_bits == POCSAG_CODEWORD_BITS) {
    pocsag_process_codeword(rx, rx->codeword);
    rx->codeword = 0;
    rx->codeword_bits = 0;
  }
}

static void pocsag_feed(void *context, bool level, uint32_t duration) {
  subghz_pocsag_rx_t *rx = context;
  uint32_t run = 0;
  if (rx->rate_index < 0)
    rx->rate_index = pocsag_find_rate(duration, &run);
  else if (!pocsag_decode_run(rx->rate_index, duration, &run)) {
    pocsag_finish_message(rx);
    pocsag_reset(rx);
    return;
  }
  if (rx->rate_index < 0)
    return;
  bool logical = !level;
  for (uint32_t index = 0; index < run; ++index)
    pocsag_process_bit(rx, logical);
}

static void pocsag_store_key(uint8_t *key) {
  for (size_t index = 0; index < sizeof(uint64_t); ++index)
    key[sizeof(uint64_t) - index - 1U] = (uint8_t)((uint64_t)POCSAG_SYNC_WORD >> (index * 8U));
}

static esp_err_t pocsag_save(void *context, subghz_fields_t *fields) {
  subghz_pocsag_rx_t *rx = context;
  uint8_t key[sizeof(uint64_t)];
  uint32_t baud = RATES[rx->rate_index >= 0 ? rx->rate_index : 1].baud;
  uint32_t ric = rx->ric;
  uint32_t function = rx->function;
  pocsag_store_key(key);
  rx->base.frame.data = POCSAG_SYNC_WORD;
  rx->base.frame.data_count_bit = POCSAG_CODEWORD_BITS;
  if (subghz_frame_write_key(&rx->base.frame, fields, key, sizeof(key)) != ESP_OK ||
      !subghz_fields_write_uint32(fields, "Baud", &baud, 1) ||
      !subghz_fields_write_uint32(fields, "RIC", &ric, 1) ||
      !subghz_fields_write_uint32(fields, "Function", &function, 1) ||
      !subghz_fields_write_string(fields, "Message", rx->message))
    return ESP_ERR_INVALID_SIZE;
  return ESP_OK;
}

static esp_err_t pocsag_load(void *context, subghz_fields_t *fields) {
  subghz_pocsag_rx_t *rx = context;
  uint32_t baud = POCSAG_BAUD_1200;
  uint32_t ric = 0;
  uint32_t function = POCSAG_FUNC_ALPHANUM;
  subghz_text_t *message = subghz_text_alloc();
  if (subghz_frame_read_bits(&rx->base.frame, fields, POCSAG_CODEWORD_BITS) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  subghz_fields_rewind(fields);
  if (subghz_fields_read_uint32(fields, "Baud", &baud, 1) && baud != POCSAG_BAUD_512 &&
      baud != POCSAG_BAUD_1200 && baud != POCSAG_BAUD_2400)
    return ESP_ERR_INVALID_ARG;
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_uint32(fields, "RIC", &ric, 1))
    return ESP_ERR_INVALID_ARG;
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_uint32(fields, "Function", &function, 1) || function > 3U)
    return ESP_ERR_INVALID_ARG;
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_string(fields, "Message", message) ||
      strlen(message->text) >= sizeof(rx->message))
    return ESP_ERR_INVALID_ARG;
  rx->rate_index = baud == POCSAG_BAUD_512 ? 0 : baud == POCSAG_BAUD_1200 ? 1 : 2;
  rx->ric = ric;
  rx->function = (uint8_t)function;
  rx->message_length = (uint16_t)strlen(message->text);
  memcpy(rx->message, message->text, rx->message_length + 1U);
  rx->base.frame.serial = ric;
  rx->base.frame.btn = (uint8_t)function;
  return ESP_OK;
}

static uint32_t pocsag_make_codeword(bool is_message, uint32_t payload) {
  uint32_t value = (payload & UINT32_C(0xFFFFF)) << 11U;
  uint32_t remainder = value;
  for (int bit = 30; bit >= 10; --bit) {
    if (remainder & (UINT32_C(1) << bit))
      remainder ^= POCSAG_BCH_POLYNOMIAL << (bit - 10);
  }
  uint32_t word = value | (remainder & UINT32_C(0x3FF));
  if (is_message)
    word |= UINT32_C(0x80000000);
  if (__builtin_parity(word))
    word |= 1U;
  return word;
}

static bool pocsag_append_bit(subghz_pocsag_tx_t *tx, bool logical, uint32_t te) {
  bool physical_high = !logical;
  if (tx->base.tx.size_upload == 0)
    return false;
  size_t used = tx->base.tx.front;
  if (used > 0 && subghz_pulse_high(tx->base.tx.upload[used - 1U]) == physical_high) {
    uint32_t duration = tx->base.tx.upload[used - 1U].duration;
    if (duration > UINT32_MAX - te)
      return false;
    tx->base.tx.upload[used - 1U].duration = duration + te;
  } else {
    if (used >= tx->base.tx.size_upload)
      return false;
    tx->base.tx.upload[used++] = subghz_pulse_make(physical_high, te);
    tx->base.tx.front = used;
  }
  return true;
}

static bool pocsag_append_word(subghz_pocsag_tx_t *tx, uint32_t word, uint32_t te) {
  for (uint8_t bit = POCSAG_CODEWORD_BITS; bit > 0; --bit)
    if (!pocsag_append_bit(tx, (word >> (bit - 1U)) & 1U, te))
      return false;
  return true;
}

static bool pocsag_append_alpha_words(subghz_pocsag_tx_t *tx,
                                      const char *message,
                                      uint32_t te,
                                      uint8_t *out_count) {
  size_t length = strlen(message);
  size_t total_bits = (length + 1U) * 7U;
  size_t words = (total_bits + POCSAG_PAYLOAD_BITS - 1U) / POCSAG_PAYLOAD_BITS;
  if (words > UINT8_MAX)
    return false;
  for (size_t word_index = 0; word_index < words; ++word_index) {
    uint32_t payload = 0;
    for (uint8_t bit = 0; bit < POCSAG_PAYLOAD_BITS; ++bit) {
      size_t stream_bit = word_index * POCSAG_PAYLOAD_BITS + bit;
      bool set = false;
      if (stream_bit < length * 7U) {
        size_t char_index = stream_bit / 7U;
        uint8_t char_bit = (uint8_t)(6U - stream_bit % 7U);
        set = ((uint8_t)message[char_index] >> char_bit) & 1U;
      }
      payload = (payload << 1U) | (set ? 1U : 0U);
    }
    if (!pocsag_append_word(tx, pocsag_make_codeword(true, payload), te))
      return false;
  }
  *out_count = (uint8_t)words;
  return true;
}

static bool pocsag_append_numeric_words(subghz_pocsag_tx_t *tx,
                                        const char *message,
                                        uint32_t te,
                                        uint8_t *out_count) {
  size_t length = strlen(message);
  size_t words = (length + 4U) / 5U;
  if (words == 0)
    words = 1;
  if (words > UINT8_MAX)
    return false;
  for (size_t word_index = 0; word_index < words; ++word_index) {
    uint32_t payload = 0;
    for (uint8_t index = 0; index < 5U; ++index) {
      char value = message[word_index * 5U + index];
      uint8_t nibble = value >= '0' && value <= '9' ? (uint8_t)(value - '0') : 0U;
      uint8_t reversed = (uint8_t)(((nibble & 0x1U) << 3U) | ((nibble & 0x2U) << 1U) |
                                   ((nibble & 0x4U) >> 1U) | ((nibble & 0x8U) >> 3U));
      payload = (payload << 4U) | reversed;
    }
    if (!pocsag_append_word(tx, pocsag_make_codeword(true, payload), te))
      return false;
  }
  *out_count = (uint8_t)words;
  return true;
}

static esp_err_t pocsag_prepare(void *context, subghz_fields_t *fields) {
  subghz_pocsag_tx_t *tx = context;
  uint32_t baud = POCSAG_BAUD_1200;
  uint32_t ric = 0;
  uint32_t function = POCSAG_FUNC_ALPHANUM;
  uint32_t repeat = 1;
  subghz_text_t *message = subghz_text_alloc();
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Baud", &baud, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "RIC", &ric, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Function", &function, 1);
  subghz_fields_rewind(fields);
  subghz_fields_read_uint32(fields, "Repeat", &repeat, 1);
  subghz_fields_rewind(fields);
  if (!subghz_fields_read_string(fields, "Message", message))
    message->text[0] = '\0';
  if ((baud != POCSAG_BAUD_512 && baud != POCSAG_BAUD_1200 && baud != POCSAG_BAUD_2400) ||
      function > POCSAG_FUNC_ALPHANUM || ric > UINT32_C(0x1FFFFF) || repeat == 0)
    return ESP_ERR_INVALID_ARG;

  size_t rate_index = baud == POCSAG_BAUD_512 ? 0U : baud == POCSAG_BAUD_1200 ? 1U : 2U;
  uint32_t te = RATES[rate_index].te_us;
  tx->base.tx.front = 0;
  tx->base.tx.size_upload = POCSAG_UPLOAD_CAPACITY;
  tx->base.tx.repeat = repeat;
  tx->base.tx.is_running = false;
  for (uint16_t bit = 0; bit < POCSAG_PREAMBLE_BITS; ++bit)
    if (!pocsag_append_bit(tx, (bit & 1U) == 0, te))
      return ESP_ERR_INVALID_SIZE;
  if (!pocsag_append_word(tx, POCSAG_SYNC_WORD, te))
    return ESP_ERR_INVALID_SIZE;
  uint32_t address_payload = ((ric >> 3U) << 2U) | (function & 0x3U);
  uint8_t address_slot = (uint8_t)((ric & 0x3U) * 2U);
  uint16_t used_codewords = 0;
  while (used_codewords < address_slot) {
    if (!pocsag_append_word(tx, POCSAG_IDLE_WORD, te))
      return ESP_ERR_INVALID_SIZE;
    ++used_codewords;
  }
  if (!pocsag_append_word(tx, pocsag_make_codeword(false, address_payload), te))
    return ESP_ERR_INVALID_SIZE;
  ++used_codewords;
  uint8_t message_words = 0;
  if (function == POCSAG_FUNC_ALPHANUM || function == POCSAG_FUNC_ALERT2) {
    if (!pocsag_append_alpha_words(tx, message->text, te, &message_words))
      return ESP_ERR_INVALID_SIZE;
  } else if (function == POCSAG_FUNC_NUMERIC) {
    if (!pocsag_append_numeric_words(tx, message->text, te, &message_words))
      return ESP_ERR_INVALID_SIZE;
  }
  used_codewords = (uint16_t)(used_codewords + message_words);
  while (used_codewords < POCSAG_CODEWORDS_PER_BATCH) {
    if (!pocsag_append_word(tx, POCSAG_IDLE_WORD, te))
      return ESP_ERR_INVALID_SIZE;
    ++used_codewords;
  }
  tx->base.tx.size_upload = tx->base.tx.front;
  tx->base.tx.front = 0;
  tx->base.tx.is_running = true;
  return ESP_OK;
}

static void pocsag_describe(void *context, subghz_text_t *text) {
  subghz_pocsag_rx_t *rx = context;
  uint32_t baud = RATES[rx->rate_index >= 0 ? rx->rate_index : 1].baud;
  subghz_text_printf(text,
                     "%s %lu baud\nRIC: %lu\nFunction: %u\nMessage: %s",
                     rx->base.frame.protocol_name,
                     (unsigned long)baud,
                     (unsigned long)rx->ric,
                     (unsigned)rx->function,
                     rx->message);
}

static const subghz_timing_t POCSAG_TIMING = {
    .te_short = POCSAG_TE_1200,
    .te_long = POCSAG_TE_1200,
    .te_delta = POCSAG_TOLERANCE_1200,
    .frame_bits = POCSAG_CODEWORD_BITS,
};

const subghz_codec_ops_t g_subghz_pocsag = {
    .timing = &POCSAG_TIMING,
    .decoder_size = sizeof(subghz_pocsag_rx_t),
    .reset = pocsag_reset,
    .feed = pocsag_feed,
    .save = pocsag_save,
    .load = pocsag_load,
    .describe = pocsag_describe,
    .encoder_size = sizeof(subghz_pocsag_tx_t),
    .capacity = POCSAG_UPLOAD_CAPACITY,
    .repeat = 1,
    .prepare = pocsag_prepare,
};
