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

// Protocol logic adapted from RogueMaster / Flipper Zero contributors (GPLv3).
// Upstream 4670a4cbe84a, lib/subghz/protocols/nero_radio.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_NERO_RADIO";

static const subghz_timing_t TIMING = {
    .te_short = 200,
    .te_long = 400,
    .te_delta = 80,
    .frame_bits = 56,
};

// "Rolling long range" (manual name) format: ~128 ms carrier, 34 x 200/200 preamble, 430/1240 sync,
// then 251 NRZ bits at 4800 baud: 11-bit header, 4 fixed sync words and 11 data words.
// Every data word is one of 64 balanced 16-chip codes, so it carries 6 bits.
// All 66 data bits change on each press (even the same button), so it can only be replayed.
// Some remotes add a few fixed chips after the frame (10010101 on one, 1001011 on a copy).
// Stored as Key = symbols 0..9 (6 bits each), Data = trailer length << 24 | trailer << 8 |
// symbol 10.
#define NERO_RADIO_DYN_COUNT_BIT   66
#define NERO_RADIO_DYN_TE          208
#define NERO_RADIO_DYN_FRAME_BITS  251
#define NERO_RADIO_DYN_HEADER      0x54C // 10101001100
#define NERO_RADIO_DYN_HEADER_BITS 11
#define NERO_RADIO_DYN_SYNC_WORDS  4
#define NERO_RADIO_DYN_DATA_WORDS  11
#define NERO_RADIO_DYN_PREAMBLE    34
#define NERO_RADIO_DYN_CARRIER     128700
#define NERO_RADIO_DYN_GAP         3000
#define NERO_RADIO_DYN_TRAIL_MAX   16

static const uint16_t nero_radio_dyn_sync[NERO_RADIO_DYN_SYNC_WORDS] = {
    0x896C,
    0x7435,
    0xCF7C,
    0x117B,
};

// Data alphabet (0x7435 only shows up as a sync word). Sorted, so the symbol value is
// just the index; the real value mapping is unknown
static const uint16_t nero_radio_dyn_symbols[64] = {
    0x117B, 0x12BD, 0x13C7, 0x14F6, 0x172E, 0x1D65, 0x1D8B, 0x1E53, 0x1ECC, 0x22DE, 0x236D,
    0x2597, 0x25EA, 0x26F1, 0x29BC, 0x2E1D, 0x2E66, 0x33B2, 0x344F, 0x3754, 0x38D5, 0x3A2B,
    0x3C78, 0x43AB, 0x44DB, 0x453D, 0x4772, 0x4AF4, 0x4DA6, 0x4E69, 0x519E, 0x5791, 0x58B3,
    0x59E8, 0x5B0D, 0x66AC, 0x691B, 0x6A87, 0x6DD0, 0x7127, 0x7259, 0x76C2, 0x85CD, 0x86A7,
    0x871B, 0x8B6A, 0x8DB1, 0x98DA, 0x9AE1, 0x9B94, 0xA176, 0xA9C3, 0xAC8E, 0xB0EC, 0xB11D,
    0xB433, 0xB689, 0xC24F, 0xC89D, 0xCE16, 0xD23A, 0xD364, 0xD455, 0xD54A,
};

// "Normal rolling" (manual name) format, same 4800 baud chips:
// ~128 ms carrier, 8 x 200/200, 400 low, 1250 high, 52 fixed chips (same on every press,
// maybe the remote ID), 1260 low, 47 x 200/200, 830 low, then 251 chips:
// 1110 + 00100100 sync, 16 Hamming(7,4) words Manchester coded (1 = 10, 0 = 01) = 64 bits,
// then 2 more Hamming(7,4) words sent as raw chips with a 0 chip between them.
// The tail always repeats the last key byte. The high nibbles of bytes 1..6 depend only on
// the high nibble of byte 0 (16 entry table, h(n ^ D) = h(n) ^ DDDDDD on one remote), so only
// ~40 of the 64 bits carry the rolling part. The button changes the high nibbles of bytes 5..6.
// The last byte follows a press counter: counter bit 0 flipping always XORs it with 0x5F,
// bits 0..1 with 0x69, bits 0..3 and up with 0x14. The algorithm is still unknown, so it can
// only be replayed. Stored as Key = 64 bits, Data = 52 fixed chips << 8 | tail.
#define NERO_RADIO_NORM_COUNT_BIT  72
#define NERO_RADIO_NORM_HEADER     0xE24 // 111000100100
#define NERO_RADIO_NORM_HEAD_BITS  12
#define NERO_RADIO_NORM_TAIL_START (NERO_RADIO_NORM_HEAD_BITS + 16 * 7 * 2)
#define NERO_RADIO_NORM_ID_BITS    52
#define NERO_RADIO_NORM_ID_PREAM   8
#define NERO_RADIO_NORM_PREAMBLE   47
// A valid raw tail plus the last Manchester chip can contain 12 consecutive lows.
#define NERO_RADIO_NORM_GAP_MIN    (13 * NERO_RADIO_DYN_TE)
#define NERO_RADIO_UPLOAD_CAPACITY 440

typedef struct {
  subghz_codec_state_t state;
  uint16_t header_count;
  uint16_t dyn_bit;
  uint16_t dyn_word;
  uint8_t dyn_last;
  uint16_t dyn_trail;
  bool norm_id_ok;
  uint64_t norm_id;
  uint8_t norm_word;
  uint8_t norm_tail;
} subghz_nero_radio_rx_t;

typedef enum {
  NERO_RADIO_RESET = 0,
  NERO_RADIO_CHECK_PREAMBULA,
  NERO_RADIO_SAVE_DURATION,
  NERO_RADIO_CHECK_DURATION,
  NERO_RADIO_DYN_DATA,
  NERO_RADIO_NORM_ID_SYNC,
  NERO_RADIO_NORM_ID,
  NERO_RADIO_NORM_DATA,
} subghz_nero_radio_decoder_step_t;

static uint8_t hamming(uint8_t nibble) {
  static const uint8_t parity[4] = {0x7, 0x6, 0x5, 0x3}; // for data bits 0..3
  uint8_t par = 0;
  for (uint8_t i = 0; i < 4; i++) {
    if (nibble & (1 << i))
      par ^= parity[i];
  }
  return (nibble << 3) | par;
}

static void reset(void *context) {
  subghz_nero_radio_rx_t *instance = context;
  instance->state.rx.parser_step = 0;
  instance->norm_id_ok = false;
}

typedef struct {
  subghz_pulse_t *upload;
  size_t index;
  bool level;
  uint32_t run;
} subghz_nero_radio_chip_writer_t;

static void write_chip(subghz_nero_radio_chip_writer_t *writer, bool bit) {
  if ((bit != writer->level) && writer->run) {
    writer->upload[writer->index++] = subghz_pulse_make(writer->level, writer->run);
    writer->run = 0;
  }
  writer->level = bit;
  writer->run += NERO_RADIO_DYN_TE;
}

static void chip_gap(subghz_nero_radio_chip_writer_t *writer, uint32_t gap) {
  if (writer->level) {
    writer->upload[writer->index++] = subghz_pulse_make(true, writer->run);
    writer->run = 0;
  }
  writer->upload[writer->index++] = subghz_pulse_make(false, writer->run + gap);
  writer->level = false;
  writer->run = 0;
}

static void preamble(subghz_nero_radio_chip_writer_t *writer, uint8_t count, uint32_t last_low) {
  for (uint8_t i = 0; i < count; i++) {
    writer->upload[writer->index++] = subghz_pulse_make(true, NERO_RADIO_DYN_TE);
    writer->upload[writer->index++] =
        subghz_pulse_make(false, (i == count - 1) ? last_low : NERO_RADIO_DYN_TE);
  }
}

static bool tx_get_upload_dyn(subghz_codec_state_t *instance) {
  // Carrier + preamble + sync + worst case one level per bit + gap
  size_t size_upload = 2 + NERO_RADIO_DYN_PREAMBLE * 2 + 2 + NERO_RADIO_DYN_FRAME_BITS +
                       NERO_RADIO_DYN_TRAIL_MAX + 1;
  if (size_upload > instance->tx.size_upload) {
    return false;
  }
  subghz_nero_radio_chip_writer_t writer = {.upload = instance->tx.upload};

  writer.upload[writer.index++] = subghz_pulse_make(true, NERO_RADIO_DYN_CARRIER);
  writer.upload[writer.index++] = subghz_pulse_make(false, 620);
  preamble(&writer, NERO_RADIO_DYN_PREAMBLE, NERO_RADIO_DYN_TE);
  writer.upload[writer.index++] = subghz_pulse_make(true, 430);
  writer.upload[writer.index++] = subghz_pulse_make(false, 1240);

  uint16_t words[NERO_RADIO_DYN_SYNC_WORDS + NERO_RADIO_DYN_DATA_WORDS];
  for (uint8_t i = 0; i < NERO_RADIO_DYN_SYNC_WORDS; i++) {
    words[i] = nero_radio_dyn_sync[i];
  }
  for (uint8_t i = 0; i < NERO_RADIO_DYN_DATA_WORDS - 1; i++) {
    words[NERO_RADIO_DYN_SYNC_WORDS + i] =
        nero_radio_dyn_symbols[(instance->frame.data >> ((9 - i) * 6)) & 0x3F];
  }
  words[NERO_RADIO_DYN_SYNC_WORDS + NERO_RADIO_DYN_DATA_WORDS - 1] =
      nero_radio_dyn_symbols[instance->frame.data_2 & 0x3F];

  for (uint16_t pos = 0; pos < NERO_RADIO_DYN_HEADER_BITS; pos++) {
    write_chip(&writer, (NERO_RADIO_DYN_HEADER >> (NERO_RADIO_DYN_HEADER_BITS - 1 - pos)) & 1);
  }
  for (uint16_t chip = 0; chip < SUBGHZ_COUNT_OF(words) * 16; chip++) {
    write_chip(&writer, (words[chip >> 4] >> (15 - (chip & 0xF))) & 1);
  }
  uint8_t trail_len = SUBGHZ_MIN((uint8_t)(instance->frame.data_2 >> 24), NERO_RADIO_DYN_TRAIL_MAX);
  for (uint8_t i = 0; i < trail_len; i++) {
    write_chip(&writer, (instance->frame.data_2 >> (8 + trail_len - 1 - i)) & 1);
  }
  chip_gap(&writer, NERO_RADIO_DYN_GAP);

  instance->tx.size_upload = writer.index;
  return true;
}

static bool tx_get_upload_norm(subghz_codec_state_t *instance) {
  // Carrier, id preamble + sync, id, preamble + start, worst case one level per chip, gap
  size_t size_upload = 2 + NERO_RADIO_NORM_ID_PREAM * 2 + 1 + NERO_RADIO_NORM_ID_BITS + 1 +
                       (NERO_RADIO_NORM_PREAMBLE + 1) * 2 + NERO_RADIO_DYN_FRAME_BITS + 1;
  if (size_upload > instance->tx.size_upload) {
    return false;
  }
  subghz_nero_radio_chip_writer_t writer = {.upload = instance->tx.upload};

  writer.upload[writer.index++] = subghz_pulse_make(true, NERO_RADIO_DYN_CARRIER);
  writer.upload[writer.index++] = subghz_pulse_make(false, 420);
  preamble(&writer, NERO_RADIO_NORM_ID_PREAM, 430);
  writer.upload[writer.index++] = subghz_pulse_make(true, 1250);
  uint64_t id = instance->frame.data_2 >> 8;
  for (uint8_t i = 0; i < NERO_RADIO_NORM_ID_BITS; i++) {
    write_chip(&writer, (id >> (NERO_RADIO_NORM_ID_BITS - 1 - i)) & 1);
  }
  chip_gap(&writer, 1260);
  preamble(&writer, NERO_RADIO_NORM_PREAMBLE + 1, 830);

  for (uint8_t i = 0; i < NERO_RADIO_NORM_HEAD_BITS; i++) {
    write_chip(&writer, (NERO_RADIO_NORM_HEADER >> (NERO_RADIO_NORM_HEAD_BITS - 1 - i)) & 1);
  }
  for (uint8_t i = 0; i < 16; i++) {
    uint8_t word = hamming((instance->frame.data >> ((15 - i) * 4)) & 0xF);
    for (uint8_t j = 0; j < 7; j++) {
      bool bit = (word >> (6 - j)) & 1;
      write_chip(&writer, bit);
      write_chip(&writer, !bit);
    }
  }
  for (uint8_t i = 0; i < 2; i++) {
    uint8_t word = hamming((instance->frame.data_2 >> ((1 - i) * 4)) & 0xF);
    if (i)
      write_chip(&writer, false);
    for (uint8_t j = 0; j < 7; j++) {
      write_chip(&writer, (word >> (6 - j)) & 1);
    }
  }
  chip_gap(&writer, NERO_RADIO_DYN_GAP);

  instance->tx.size_upload = writer.index;
  return true;
}

static bool build_waveform(subghz_codec_state_t *instance) {
  if (instance->frame.data_count_bit == NERO_RADIO_DYN_COUNT_BIT) {
    return tx_get_upload_dyn(instance);
  }
  if (instance->frame.data_count_bit == NERO_RADIO_NORM_COUNT_BIT) {
    return tx_get_upload_norm(instance);
  }
  size_t index = 0;
  size_t size_upload = 49 * 2 + 2 + (instance->frame.data_count_bit * 2);
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  for (uint8_t i = 0; i < 49; i++) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
  }

  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)830);
  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);

  for (uint8_t i = instance->frame.data_count_bit; i > 1; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }
  if (SUBGHZ_BIT(instance->frame.data, 0)) {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
    if (instance->frame.data_count_bit == 57) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)1300);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 23);
    }
  } else {
    instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
    if (instance->frame.data_count_bit == 57) {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)1300);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 23);
    }
  }
  return true;
}

static esp_err_t deserialize_key(subghz_frame_t *generic, subghz_fields_t *fields) {
  esp_err_t ret = subghz_frame_read_bits(generic, fields, TIMING.frame_bits);
  if (ret != ESP_ERR_INVALID_ARG) {
    return ret;
  }
  if (generic->data_count_bit == 57) {
    return ESP_OK;
  }
  if ((generic->data_count_bit != NERO_RADIO_DYN_COUNT_BIT) &&
      (generic->data_count_bit != NERO_RADIO_NORM_COUNT_BIT)) {
    return ret;
  }

  uint8_t key_data[sizeof(uint64_t)] = {0};
  if (!subghz_fields_rewind(fields) ||
      !subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
    return ESP_ERR_INVALID_ARG;
  }
  generic->data_2 = 0;
  for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
    generic->data_2 = generic->data_2 << 8 | key_data[i];
  }
  return ESP_OK;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  // A reload must stop the old frame and restore capacity after size_upload held its length.
  instance->tx.is_running = false;
  instance->tx.front = 0;
  instance->tx.repeat = 3;
  instance->tx.size_upload = NERO_RADIO_UPLOAD_CAPACITY;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = deserialize_key(&instance->frame, fields);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_rewind(fields);
    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static bool dyn_add_bit(subghz_nero_radio_rx_t *instance, bool bit) {
  uint16_t pos = instance->dyn_bit++;
  if (pos >= NERO_RADIO_DYN_FRAME_BITS) {
    // Fixed trailer some remotes send after the frame
    if (pos >= NERO_RADIO_DYN_FRAME_BITS + NERO_RADIO_DYN_TRAIL_MAX)
      return false;
    instance->dyn_trail = (instance->dyn_trail << 1) | bit;
    return true;
  }
  if (pos < NERO_RADIO_DYN_HEADER_BITS) {
    return bit == ((NERO_RADIO_DYN_HEADER >> (NERO_RADIO_DYN_HEADER_BITS - 1 - pos)) & 1);
  }

  pos -= NERO_RADIO_DYN_HEADER_BITS;
  instance->dyn_word = (instance->dyn_word << 1) | bit;
  if ((pos & 0xF) != 0xF)
    return true;

  uint8_t word = pos >> 4;
  if (word < NERO_RADIO_DYN_SYNC_WORDS) {
    return instance->dyn_word == nero_radio_dyn_sync[word];
  }
  for (uint8_t i = 0; i < SUBGHZ_COUNT_OF(nero_radio_dyn_symbols); i++) {
    if (nero_radio_dyn_symbols[i] != instance->dyn_word)
      continue;
    if (word == NERO_RADIO_DYN_SYNC_WORDS + NERO_RADIO_DYN_DATA_WORDS - 1) {
      instance->dyn_last = i;
    } else {
      instance->state.rx.decode_data = (instance->state.rx.decode_data << 6) | i;
    }
    return true;
  }
  return false;
}

static bool norm_add_bit(subghz_nero_radio_rx_t *instance, bool bit) {
  uint16_t pos = instance->dyn_bit++;
  if (pos >= NERO_RADIO_DYN_FRAME_BITS)
    return false;
  if (pos < NERO_RADIO_NORM_HEAD_BITS) {
    return bit == ((NERO_RADIO_NORM_HEADER >> (NERO_RADIO_NORM_HEAD_BITS - 1 - pos)) & 1);
  }

  uint16_t word_end;
  if (pos < NERO_RADIO_NORM_TAIL_START) {
    uint16_t rel = pos - NERO_RADIO_NORM_HEAD_BITS;
    if (!(rel & 1)) {
      instance->dyn_word = bit;
      return true;
    }
    if (instance->dyn_word == bit)
      return false; // not Manchester
    instance->norm_word = (instance->norm_word << 1) | instance->dyn_word;
    word_end = (rel >> 1) % 7 == 6;
  } else {
    uint16_t rel = pos - NERO_RADIO_NORM_TAIL_START;
    if (rel == 7)
      return !bit;
    instance->norm_word = (instance->norm_word << 1) | bit;
    word_end = (rel == 6) || (rel == 14);
  }
  if (!word_end)
    return true;

  for (uint8_t nibble = 0; nibble < 16; nibble++) {
    if (hamming(nibble) != (instance->norm_word & 0x7F))
      continue;
    if (pos < NERO_RADIO_NORM_TAIL_START) {
      instance->state.rx.decode_data = (instance->state.rx.decode_data << 4) | nibble;
    } else {
      instance->norm_tail = (instance->norm_tail << 4) | nibble;
    }
    return true;
  }
  return false;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_nero_radio_rx_t *instance = context;

  switch (instance->state.rx.parser_step) {
    case NERO_RADIO_RESET:
      if ((level) && (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
        instance->state.rx.parser_step = NERO_RADIO_CHECK_PREAMBULA;
        instance->state.rx.te_last = duration;
        instance->header_count = 0;
      }
      break;
    case NERO_RADIO_CHECK_PREAMBULA:
      if (level) {
        if ((DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) ||
            (DURATION_DIFF(duration, TIMING.te_short * 4) < TIMING.te_delta) ||
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          instance->state.rx.te_last = duration;
        } else {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
        }
      } else if ((DURATION_DIFF(duration, 1240) < 200) &&
                 (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta)) {
        // Found dynamic format sync
        if (instance->header_count > 25) {
          instance->state.rx.parser_step = NERO_RADIO_DYN_DATA;
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->dyn_bit = 0;
          instance->dyn_word = 0;
          instance->dyn_trail = 0;
        } else {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
        }
      } else if ((DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) &&
                 (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                 (instance->header_count >= NERO_RADIO_NORM_ID_PREAM - 3)) {
        // Found normal rolling id block sync, 1250 us high follows
        instance->state.rx.parser_step = NERO_RADIO_NORM_ID_SYNC;
      } else if ((DURATION_DIFF(duration, 830) < 120) &&
                 (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                 (instance->header_count > 40)) {
        // Found normal rolling start
        instance->state.rx.parser_step = NERO_RADIO_NORM_DATA;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->dyn_bit = 0;
        instance->norm_word = 0;
        instance->norm_tail = 0;
      } else if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) {
          // Found header
          instance->header_count++;
          break;
        } else if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short * 4) <
                   TIMING.te_delta) {
          // Found start bit
          if (instance->header_count > 40) {
            instance->state.rx.parser_step = NERO_RADIO_SAVE_DURATION;
            instance->state.rx.decode_data = 0;
            instance->state.rx.decode_count_bit = 0;
          } else {
            instance->state.rx.parser_step = NERO_RADIO_RESET;
          }
        } else {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
        }
      } else {
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      }
      break;
    case NERO_RADIO_SAVE_DURATION:
      if (level) {
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = NERO_RADIO_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      }
      break;
    case NERO_RADIO_CHECK_DURATION:
      if (!level) {
        // Data lows are 200/400 us, frames end with 1.0..1.3 ms or a longer gap
        if (duration >= ((uint32_t)900)) {
          // Found stop bit
          if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->state.rx, 0);
          } else if (DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->state.rx, 1);
          }
          instance->state.rx.parser_step = NERO_RADIO_RESET;
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) ||
              (instance->state.rx.decode_count_bit == TIMING.frame_bits + 1)) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          instance->state.rx.parser_step = NERO_RADIO_RESET; //-V1048
          break;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = NERO_RADIO_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = NERO_RADIO_SAVE_DURATION;
        } else {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
        }
      } else {
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      }
      break;
    case NERO_RADIO_DYN_DATA:
      if (!level && (duration >= 1500)) {
        // Gap: trailing zero chips of the last word merge into it
        bool valid = (instance->dyn_bit + 8) >= NERO_RADIO_DYN_FRAME_BITS;
        while (valid && instance->dyn_bit < NERO_RADIO_DYN_FRAME_BITS) {
          valid = dyn_add_bit(instance, false);
        }
        if (valid) {
          instance->state.frame.data = instance->state.rx.decode_data;
          uint32_t trail_len = instance->dyn_bit - NERO_RADIO_DYN_FRAME_BITS;
          instance->state.frame.data_2 = ((uint64_t)trail_len << 24) |
                                         ((uint32_t)instance->dyn_trail << 8) | instance->dyn_last;
          instance->state.frame.data_count_bit = NERO_RADIO_DYN_COUNT_BIT;
          instance->state.rx.decode_count_bit = NERO_RADIO_DYN_COUNT_BIT;

          subghz_codec_emit(&instance->state);
        }
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      } else {
        uint32_t count = (duration + NERO_RADIO_DYN_TE / 2) / NERO_RADIO_DYN_TE;
        if ((count == 0) || (count > 7)) {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
          break;
        }
        for (uint32_t i = 0; i < count; i++) {
          if (!dyn_add_bit(instance, level)) {
            instance->state.rx.parser_step = NERO_RADIO_RESET;
            break;
          }
        }
      }
      break;
    case NERO_RADIO_NORM_ID_SYNC:
      if (level && (DURATION_DIFF(duration, 1250) < 200)) {
        instance->state.rx.parser_step = NERO_RADIO_NORM_ID;
        instance->dyn_bit = 0;
        instance->norm_id = 0;
        instance->norm_id_ok = false;
      } else {
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      }
      break;
    case NERO_RADIO_NORM_ID:
      if (!level && (duration >= 1000)) {
        // Low before the main preamble ends the id block
        instance->norm_id_ok = (instance->dyn_bit == NERO_RADIO_NORM_ID_BITS);
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      } else {
        uint32_t count = (duration + NERO_RADIO_DYN_TE / 2) / NERO_RADIO_DYN_TE;
        instance->dyn_bit += count;
        if ((count == 0) || (count > 7) || (instance->dyn_bit > NERO_RADIO_NORM_ID_BITS)) {
          instance->state.rx.parser_step = NERO_RADIO_RESET;
          break;
        }
        for (uint32_t i = 0; i < count; i++) {
          instance->norm_id = (instance->norm_id << 1) | level;
        }
      }
      break;
    case NERO_RADIO_NORM_DATA:
      if (!level && (duration >= NERO_RADIO_NORM_GAP_MIN)) {
        // Gap: trailing zero chips of the tail merge into it
        bool valid = instance->norm_id_ok && (NERO_RADIO_DYN_FRAME_BITS - instance->dyn_bit) <= 16;
        while (valid && instance->dyn_bit < NERO_RADIO_DYN_FRAME_BITS) {
          valid = norm_add_bit(instance, false);
        }
        // The raw tail repeats the last key byte
        valid = valid && (instance->norm_tail == (instance->state.rx.decode_data & 0xFF));
        if (valid) {
          instance->state.frame.data = instance->state.rx.decode_data;
          instance->state.frame.data_2 = (instance->norm_id << 8) | instance->norm_tail;
          instance->state.frame.data_count_bit = NERO_RADIO_NORM_COUNT_BIT;
          instance->state.rx.decode_count_bit = NERO_RADIO_NORM_COUNT_BIT;

          subghz_codec_emit(&instance->state);
        }
        instance->norm_id_ok = false;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.parser_step = NERO_RADIO_RESET;
      } else {
        uint32_t count = (duration + NERO_RADIO_DYN_TE / 2) / NERO_RADIO_DYN_TE;
        if ((count == 0) || (count > 16)) {
          instance->norm_id_ok = false;
          instance->state.rx.parser_step = NERO_RADIO_RESET;
          break;
        }
        for (uint32_t i = 0; i < count; i++) {
          if (!norm_add_bit(instance, level)) {
            instance->norm_id_ok = false;
            instance->state.rx.parser_step = NERO_RADIO_RESET;
            break;
          }
        }
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_nero_radio_rx_t *instance = context;
  return deserialize_key(&instance->state.frame, fields);
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_nero_radio_rx_t *instance = context;
  esp_err_t ret = subghz_frame_write(&instance->state.frame, fields);
  if ((instance->state.frame.data_count_bit == NERO_RADIO_DYN_COUNT_BIT) ||
      (instance->state.frame.data_count_bit == NERO_RADIO_NORM_COUNT_BIT)) {
    ret = subghz_frame_append_data(ret, &instance->state.frame, fields);
  }
  return ret;
}

static void parse_data(subghz_frame_t *instance) {
  // Key samples from unit tests
  // 57250501049DD3
  // 57250502049D13

  // Samples from remote
  // 36E4E80104A644
  // 36E4E80204A684
  // 36E4E80304A604
  // 36E4E80404A6E4

  // Held button, one remote (n = hold counter, steps every ~8 frames, restarts per press)
  // F6C18102 n1 6r E5   r = n bit reversed: 0160 1168 2164 316C ... D16B F16F
  // F6C18101 n1 6r 25
  // 57 bit remote, extra bit trails: B2230602 n4 Br 96 + 1, r = 2 for n = 1
  // So r = bit reversed n ^ per remote const (0, A, D seen)

  // possible contents
  // serial  button  hold cnt  ?    check
  // 5725050 1       0         49D  D3
  // 5725050 2       0         49D  13
  // 36E4E80 1       0         4A6  44
  // F6C1810 2       D         16B  E5
  // check depends on serial and button only, not a CRC8 or sum

  // 57 bit frames carry one extra trailing bit
  uint64_t data = instance->data >> (instance->data_count_bit - 56);
  instance->serial = data >> 28;
  instance->btn = (data >> 24) & 0xF;
  instance->cnt = (data >> 20) & 0xF;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_nero_radio_rx_t *instance = context;

  uint32_t code_found_hi = instance->state.frame.data >> 32;
  uint32_t code_found_lo = instance->state.frame.data & 0x00000000ffffffff;

  if (instance->state.frame.data_count_bit == NERO_RADIO_DYN_COUNT_BIT) {
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:0x%lX%08lX\r\n"
                           "Data:%02X\r\n"
                           "Rolling long range,\r\nreplay only\r\n",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           code_found_hi,
                           code_found_lo,
                           (uint8_t)instance->state.frame.data_2);
    return;
  }
  if (instance->state.frame.data_count_bit == NERO_RADIO_NORM_COUNT_BIT) {
    uint64_t id = instance->state.frame.data_2 >> 8;
    subghz_text_cat_printf(output,
                           "%s %dbit\r\n"
                           "Key:0x%08lX%08lX\r\n"
                           "Id:0x%05lX%08lX Tail:%02X\r\n"
                           "Rolling, replay only\r\n",
                           instance->state.frame.protocol_name,
                           instance->state.frame.data_count_bit,
                           code_found_hi,
                           code_found_lo,
                           (uint32_t)(id >> 32),
                           (uint32_t)id,
                           (uint8_t)instance->state.frame.data_2);
    return;
  }

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->state.frame.data, instance->state.frame.data_count_bit);

  uint32_t code_found_reverse_hi = code_found_reverse >> 32;
  uint32_t code_found_reverse_lo = code_found_reverse & 0x00000000ffffffff;

  parse_data(&instance->state.frame);

  subghz_text_cat_printf(
      output,
      "%s %dbit\r\n"
      "Key:0x%lX%08lX\r\n"
      "Yek:0x%lX%08lX\r\n"
      "Sn:0x%07lX Btn:%X\r\n"
      "Hold:%lX Chk:0x%02X\r\n",
      instance->state.frame.protocol_name,
      instance->state.frame.data_count_bit,
      code_found_hi,
      code_found_lo,
      code_found_reverse_hi,
      code_found_reverse_lo,
      instance->state.frame.serial,
      instance->state.frame.btn,
      instance->state.frame.cnt,
      (uint8_t)(instance->state.frame.data >> (instance->state.frame.data_count_bit - 56)));
}

const subghz_codec_ops_t g_subghz_nero_radio = {
    .decoder_size = sizeof(subghz_nero_radio_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = NERO_RADIO_UPLOAD_CAPACITY,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
