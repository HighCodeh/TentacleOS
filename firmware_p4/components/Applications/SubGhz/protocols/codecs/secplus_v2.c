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
// Upstream 4670a4cbe84a, lib/subghz/protocols/secplus_v2.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_SECPLUS_V2";

/*
 * Help
 * https://github.com/argilo/secplus
 * https://github.com/merbanan/rtl_433/blob/master/src/devices/secplus_v2.c
 */

#define SECPLUS_V2_HEADER      0x3C0000000000
#define SECPLUS_V2_HEADER_MASK 0xFFFF3C0000000000
#define SECPLUS_V2_PACKET_1    0x000000000000
#define SECPLUS_V2_PACKET_2    0x010000000000
#define SECPLUS_V2_PACKET_MASK 0x30000000000

/*
 * Security+ 2.0 also has a longer, 86 bit frame used by keypads. It is a 22 bit
 * preamble (0x3C | packet id) followed by 64 bits of payload; only the payload is
 * stored. The three mixing buffers are 18 bits wide instead of 10, the extra low
 * byte of each carrying a 16 bit "data" field. The two halves together make a 32 bit
 * word whose 8 nibbles XORed with the button must be zero, and whose top half is the
 * keypad PIN (byte swapped).
 */
#define SECPLUS_V2_86_COUNT_BIT    86
#define SECPLUS_V2_86_PREAMBLE     0x3CUL
#define SECPLUS_V2_86_PREAMBLE_BIT 22

/*
 * A keypad opens every 86 bit frame with a te_short pulse and a te_long gap, ahead of
 * the manchester preamble. Those two entries are not part of the 86 bits and cannot be
 * produced by the manchester encoder, so they are written out on their own. A 62 bit
 * remote has no such lead in.
 */
#define SECPLUS_V2_86_LEAD_IN 2

/* A keypad puts four pairs on the air per key press, a 62 bit remote three. */
#define SECPLUS_V2_86_REPEAT 4

/*
 * Idle the transmitter leaves behind each half, in units of te_long. A remote holds it
 * tight: 64 gaps measured off the air run 68.6 ms to 69.2 ms, mean 69.0 ms, so 138. A
 * keypad is not that regular, 28 gaps wander between 89.0 ms and 92.1 ms, mean 90.9 ms,
 * so the receiver has to accept at least that spread and 182 sits in the middle of it.
 */
#define SECPLUS_V2_GAP_62 138
#define SECPLUS_V2_GAP_86 182

/*
 * Lead in gap the receiver syncs on, in units of te_long. A 62 bit remote leaves about
 * 130 of them ahead of each half, the 86 bit keypad about 179, so both windows have to
 * be accepted or a keypad never leaves the reset step.
 */
#define SECPLUS_V2_SYNC_62       130
#define SECPLUS_V2_SYNC_62_DELTA 100
#define SECPLUS_V2_SYNC_86       179
#define SECPLUS_V2_SYNC_86_DELTA 72

/*
 * The two halves of one transmission follow each other closely. A first half left over
 * from an earlier press cannot belong to the second half being decoded now, so drop it
 * once the gap between frames grows past te_long * 358.
 */
#define SECPLUS_V2_PAIR_TIMEOUT 358

/* Manchester emits at most two entries per bit, and each of the two packets adds a
 * finish entry, a trailing gap and, for a keypad, the two lead in entries. The 86 bit
 * frame is the longest:
 *   ((22 preamble + 64 payload) * 2 + 2 + 2) * 2 = 352
 * The 62 bit frame needs 252, which is why a 256 entry buffer used to be enough. */
#define SECPLUS_V2_ENCODER_UPLOAD_SIZE 384
#define SECPLUS_V2_P_MASK_62           0x03FFu
#define SECPLUS_V2_P_MASK_86           0x3FFFFu

static const subghz_timing_t TIMING = {
    .te_short = 250,
    .te_long = 500,
    .te_delta = 110,
    .frame_bits = 62,
};

typedef struct {
  subghz_codec_state_t state;
  uint64_t secplus_packet_1;
  uint32_t secplus_data; // 86 bit frames only
  subghz_manchester_state_t manchester_saved_state;
  // width of the half held in secplus_packet_1, so a 62 bit half can never be
  // handed to the 86 bit reconstruction or the other way round
  uint8_t secplus_packet_1_count_bit;
  uint8_t packet_id;
} subghz_secplus_v2_rx_t;

typedef struct {
  subghz_codec_state_t state;
  uint64_t secplus_packet_1;
  uint32_t secplus_data; // 86 bit frames only
} subghz_secplus_v2_tx_t;

typedef enum {
  SEC_PLUS_V2_RESET = 0,
  SEC_PLUS_V2_DECODER_DATA,
} subghz_sec_plus_v2_decoder_step_t;

static void reset(void *context);

static void encode_86(subghz_secplus_v2_tx_t *instance);

static bool mix_invet(uint8_t invert, uint32_t p[], uint32_t mask) {
  // selectively invert buffers
  switch (invert) {
    case 0x00: // 0b0000 (True, True, False),
      p[0] = ~p[0] & mask;
      p[1] = ~p[1] & mask;
      break;
    case 0x01: // 0b0001 (False, True, False),
      p[1] = ~p[1] & mask;
      break;
    case 0x02: // 0b0010 (False, False, True),
      p[2] = ~p[2] & mask;
      break;
    case 0x04: // 0b0100 (True, True, True),
      p[0] = ~p[0] & mask;
      p[1] = ~p[1] & mask;
      p[2] = ~p[2] & mask;
      break;
    case 0x05: // 0b0101 (True, False, True),
    case 0x0a: // 0b1010 (True, False, True),
      p[0] = ~p[0] & mask;
      p[2] = ~p[2] & mask;
      break;
    case 0x06: // 0b0110 (False, True, True),
      p[1] = ~p[1] & mask;
      p[2] = ~p[2] & mask;
      break;
    case 0x08: // 0b1000 (True, False, False),
      p[0] = ~p[0] & mask;
      break;
    case 0x09: // 0b1001 (False, False, False),
      break;
    default:

      return false;
  }
  return true;
}

static bool mix_order_decode(uint8_t order, uint32_t p[]) {
  uint32_t a = p[0], b = p[1], c = p[2];

  // selectively reorder buffers
  switch (order) {
    case 0x06: // 0b0110  2, 1, 0],
    case 0x09: // 0b1001  2, 1, 0],
      p[2] = a;
      // p[1]: no change
      p[0] = c;
      break;
    case 0x08: // 0b1000  1, 2, 0],
    case 0x04: // 0b0100  1, 2, 0],
      p[1] = a;
      p[2] = b;
      p[0] = c;
      break;
    case 0x01: // 0b0001 2, 0, 1],
      p[2] = a;
      p[0] = b;
      p[1] = c;
      break;
    case 0x00: // 0b0000  0, 2, 1],
      // p[0]: no change
      p[2] = b;
      p[1] = c;
      break;
    case 0x05: // 0b0101 1, 0, 2],
      p[1] = a;
      p[0] = b;
      // p[2]: no change
      break;
    case 0x02: // 0b0010 0, 1, 2],
    case 0x0A: // 0b1010 0, 1, 2],
      // no reordering
      break;
    default:

      return false;
  }
  return true;
}

static bool mix_order_encode(uint8_t order, uint32_t p[]) {
  uint32_t a, b, c;

  // selectively reorder buffers
  switch (order) {
    case 0x06: // 0b0110  2, 1, 0],
    case 0x09: // 0b1001  2, 1, 0],
      a = p[2];
      b = p[1];
      c = p[0];
      break;
    case 0x08: // 0b1000  1, 2, 0],
    case 0x04: // 0b0100  1, 2, 0],
      a = p[1];
      b = p[2];
      c = p[0];
      break;
    case 0x01: // 0b0001 2, 0, 1],
      a = p[2];
      b = p[0];
      c = p[1];
      break;
    case 0x00: // 0b0000  0, 2, 1],
      a = p[0];
      b = p[2];
      c = p[1];
      break;
    case 0x05: // 0b0101 1, 0, 2],
      a = p[1];
      b = p[0];
      c = p[2];
      break;
    case 0x02: // 0b0010 0, 1, 2],
    case 0x0A: // 0b1010 0, 1, 2],
      a = p[0];
      b = p[1];
      c = p[2];
      break;
    default:

      return false;
  }

  p[0] = a;
  p[1] = b;
  p[2] = c;
  return true;
}

static bool decode_half(uint64_t data, uint8_t roll_array[], uint32_t *fixed) {
  uint8_t order = (data >> 34) & 0x0f;
  uint8_t invert = (data >> 30) & 0x0f;
  uint32_t p[3] = {0};

  for (int i = 29; i >= 0; i -= 3) {
    p[0] = p[0] << 1 | SUBGHZ_BIT(data, i);
    p[1] = p[1] << 1 | SUBGHZ_BIT(data, i - 1);
    p[2] = p[2] << 1 | SUBGHZ_BIT(data, i - 2);
  }

  if (!mix_invet(invert, p, SECPLUS_V2_P_MASK_62))
    return false;
  if (!mix_order_decode(order, p))
    return false;

  data = order << 4 | invert;
  int k = 0;
  for (int i = 6; i >= 0; i -= 2) {
    roll_array[k] = (data >> i) & 0x03;
    if (roll_array[k++] == 3) {
      return false;
    }
  }

  for (int i = 8; i >= 0; i -= 2) {
    roll_array[k] = (p[2] >> i) & 0x03;
    if (roll_array[k++] == 3) {
      return false;
    }
  }

  fixed[0] = p[0] << 10 | p[1];
  return true;
}

static bool
decode_half_86(uint64_t data, uint8_t roll_array[9], uint32_t *fixed, uint16_t *data_part) {
  if ((data >> 62) != 1)
    return false;

  uint8_t invert = (data >> 54) & 0x0F;
  uint8_t order = (data >> 58) & 0x0F;
  uint32_t p[3] = {0};

  for (int i = 53; i >= 0; i -= 3) {
    p[0] = p[0] << 1 | SUBGHZ_BIT(data, i);
    p[1] = p[1] << 1 | SUBGHZ_BIT(data, i - 1);
    p[2] = p[2] << 1 | SUBGHZ_BIT(data, i - 2);
  }

  if (!mix_invet(invert, p, SECPLUS_V2_P_MASK_86))
    return false;
  if (!mix_order_decode(order, p))
    return false;

  uint8_t digits[13];
  uint32_t hdr = (uint32_t)order << 4 | invert;
  digits[0] = (uint8_t)(order >> 2);
  digits[1] = (uint8_t)((hdr >> 4) & 0x03);
  digits[2] = (uint8_t)((hdr >> 2) & 0x03);
  digits[3] = (uint8_t)(hdr & 0x03);
  for (uint8_t i = 0; i < 4; i++) {
    if (digits[i] == 3) {
      return false;
    }
  }
  uint8_t k = 4;
  for (int i = 16; i >= 0; i -= 2) {
    digits[k] = (uint8_t)((p[2] >> i) & 0x03);
    if (digits[k] == 3) {
      return false;
    }
    k++;
  }
  // the tail repeats the head, use it as a consistency check
  for (uint8_t i = 0; i < 4; i++) {
    if (digits[i] != digits[i + 9])
      return false;
  }

  memcpy(roll_array, digits, 9);
  *fixed = (uint32_t)(((p[0] << 2) & 0xFFC00) | ((p[1] >> 8) & 0x3FF));
  *data_part = (uint16_t)((p[0] << 8) | (p[1] & 0xFF));
  return true;
}

static uint64_t encode_half_86(const uint8_t roll_array[9], uint32_t fixed, uint16_t data_part) {
  uint32_t p[3];
  p[0] = (((fixed >> 10) & 0x3FF) << 8) | ((data_part >> 8) & 0xFF);
  p[1] = ((fixed & 0x3FF) << 8) | (data_part & 0xFF);
  p[2] = (uint32_t)roll_array[4] << 16 | (uint32_t)roll_array[5] << 14 |
         (uint32_t)roll_array[6] << 12 | (uint32_t)roll_array[7] << 10 |
         (uint32_t)roll_array[8] << 8 | (uint32_t)roll_array[0] << 6 |
         (uint32_t)roll_array[1] << 4 | (uint32_t)roll_array[2] << 2 | (uint32_t)roll_array[3];

  uint8_t order = (uint8_t)(roll_array[0] << 2 | roll_array[1]);
  uint8_t invert = (uint8_t)(roll_array[2] << 2 | roll_array[3]);

  if (!mix_order_encode(order, p))
    return 0;
  if (!mix_invet(invert, p, SECPLUS_V2_P_MASK_86))
    return 0;

  uint64_t data = 0;
  for (int i = 0; i < 18; i++) {
    data <<= 3;
    data |= (uint64_t)SUBGHZ_BIT(p[0], 17 - i) << 2 | (uint64_t)SUBGHZ_BIT(p[1], 17 - i) << 1 |
            (uint64_t)SUBGHZ_BIT(p[2], 17 - i);
  }
  data |= (uint64_t)order << 58 | (uint64_t)invert << 54 | (1ULL << 62);
  return data;
}

static bool rolling_join(const uint8_t roll_1[9], const uint8_t roll_2[9], uint32_t *rolling) {
  uint8_t d[18];
  d[0] = roll_2[8];
  d[1] = roll_1[8];
  for (uint8_t i = 0; i < 4; i++) {
    d[2 + i] = roll_2[4 + i];
    d[6 + i] = roll_1[4 + i];
    d[10 + i] = roll_2[i];
    d[14 + i] = roll_1[i];
  }
  uint32_t v = 0;
  for (uint8_t i = 0; i < 18; i++) {
    v = (v * 3) + d[i];
  }
  if (v >= 0x10000000)
    return false;
  *rolling = subghz_bits_reverse_key(v, 28);
  return true;
}

static bool remote_controller_86(subghz_frame_t *instance, uint64_t packet_1, uint32_t *data_out) {
  uint8_t roll_1[9] = {0};
  uint8_t roll_2[9] = {0};
  uint32_t fixed_1 = 0;
  uint32_t fixed_2 = 0;
  uint16_t data_1 = 0;
  uint16_t data_2 = 0;
  uint32_t rolling = 0;

  if (!decode_half_86(packet_1, roll_1, &fixed_1, &data_1))
    return false;
  if (!decode_half_86(instance->data, roll_2, &fixed_2, &data_2))
    return false;
  if (!rolling_join(roll_1, roll_2, &rolling)) {
    return false;
  }

  const uint32_t data_word = ((uint32_t)data_1 << 16) | data_2;
  /*
   * The whole byte at bits 19..12 of fixed_1 is the button field, exactly as in the
   * 62 bit frame. It has to be kept whole: generic.serial is 32 bit while the serial
   * built below is 40, so those eight bits are the ones the store drops, and
   * encode_86() is what puts them back. Taking only a nibble here loses fixed_1
   * bits 19..16 for good and the rebuilt packet 1 no longer matches the keypad.
   * Only the low nibble takes part in the data checksum.
   */
  const uint8_t btn = (uint8_t)(fixed_1 >> 12);

  // the 8 nibbles of the data word XORed with the button must cancel out
  uint8_t check = btn & 0x0F;
  for (uint8_t i = 0; i < 32; i += 4) {
    check ^= (data_word >> i) & 0x0F;
  }
  if (check != 0) {
    return false;
  }

  instance->cnt = rolling;
  instance->btn = btn;
  instance->serial = fixed_1 << 20 | fixed_2;
  *data_out = data_word;
  return true;
}

/*
 * The keypad PIN of an 86 bit frame lives in the top half of the data word, byte
 * swapped, so a captured signal already carries it and it is saved along with the rest.
 * The "Pin" key in the file stays authoritative: setting it, by hand or with the
 * Security+ PIN app, makes the encoder rebuild the data word around the new value.
 */
#define SECPLUS_V2_PIN_UNSET 0xFFFFu
#define SECPLUS_V2_PIN_MAX   9999u

/*
 * The PIN of the signal the decoder currently holds, when it came from a file rather
 * than off the air. Owned by the decoder alone: set in its deserialize(), cleared in
 * its reset(), read only by get_string(). The encoder keeps its own local copy so a
 * transmission can never leave a PIN behind for an unrelated signal to display.
 */
static uint16_t s_secplus_v2_pin = SECPLUS_V2_PIN_UNSET;

static uint16_t pin_extract(uint32_t data_word) {
  uint16_t high = (uint16_t)(data_word >> 16);
  uint16_t pin = (uint16_t)((high << 8) | (high >> 8));
  return (pin <= SECPLUS_V2_PIN_MAX) ? pin : SECPLUS_V2_PIN_UNSET;
}

static uint32_t pin_apply(uint32_t data_word, uint16_t pin) {
  uint16_t high = (uint16_t)((pin << 8) | (pin >> 8));
  return ((uint32_t)high << 16) | (data_word & 0xFFFF);
}

static uint16_t pin_read(subghz_fields_t *fields) {
  uint16_t pin = SECPLUS_V2_PIN_UNSET;
  subghz_text_t *tmp = subghz_text_alloc();
  if (subghz_fields_rewind(fields) && subghz_fields_read_string(fields, "Pin", tmp)) {
    subghz_text_trim(tmp);
    if (!(tmp->text[0] == 0)) {
      int value = atoi(tmp->text);
      if ((value >= 0) && (value <= (int)SECPLUS_V2_PIN_MAX))
        pin = (uint16_t)value;
    }
  }

  return pin;
}

static void remote_controller(subghz_frame_t *instance, uint64_t packet_1) {
  uint32_t fixed_1[1];
  uint8_t roll_1[9] = {0};
  uint32_t fixed_2[1];
  uint8_t roll_2[9] = {0};
  uint8_t rolling_digits[18] = {0};

  if (decode_half(packet_1, roll_1, fixed_1) && decode_half(instance->data, roll_2, fixed_2)) {
    rolling_digits[0] = roll_2[8];
    rolling_digits[1] = roll_1[8];

    rolling_digits[2] = roll_2[4];
    rolling_digits[3] = roll_2[5];
    rolling_digits[4] = roll_2[6];
    rolling_digits[5] = roll_2[7];

    rolling_digits[6] = roll_1[4];
    rolling_digits[7] = roll_1[5];
    rolling_digits[8] = roll_1[6];
    rolling_digits[9] = roll_1[7];

    rolling_digits[10] = roll_2[0];
    rolling_digits[11] = roll_2[1];
    rolling_digits[12] = roll_2[2];
    rolling_digits[13] = roll_2[3];

    rolling_digits[14] = roll_1[0];
    rolling_digits[15] = roll_1[1];
    rolling_digits[16] = roll_1[2];
    rolling_digits[17] = roll_1[3];

    uint32_t rolling = 0;
    for (int i = 0; i < 18; i++) {
      rolling = (rolling * 3) + rolling_digits[i];
    }
    // Max value = 2^28 (268435456)
    if (rolling >= 0x10000000) {
      instance->cnt = 0;
      instance->btn = 0;
      instance->serial = 0;
    } else {
      instance->cnt = subghz_bits_reverse_key(rolling, 28);
      instance->btn = fixed_1[0] >> 12;
      instance->serial = fixed_1[0] << 20 | fixed_2[0];
    }
  } else {
    instance->cnt = 0;
    instance->btn = 0;
    instance->serial = 0;
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static uint64_t encode_half(uint8_t roll_array[], uint32_t fixed) {
  uint64_t data = 0;
  uint32_t p[3] = {(fixed >> 10) & 0x3FF, fixed & 0x3FF, 0};
  uint8_t order = roll_array[0] << 2 | roll_array[1];
  uint8_t invert = roll_array[2] << 2 | roll_array[3];
  p[2] = (uint32_t)roll_array[4] << 8 | roll_array[5] << 6 | roll_array[6] << 4 |
         roll_array[7] << 2 | roll_array[8];

  if (!mix_order_encode(order, p))
    return 0;
  if (!mix_invet(invert, p, SECPLUS_V2_P_MASK_62))
    return 0;

  for (int i = 0; i < 10; i++) {
    data <<= 3;
    data |= SUBGHZ_BIT(p[0], 9 - i) << 2 | SUBGHZ_BIT(p[1], 9 - i) << 1 | SUBGHZ_BIT(p[2], 9 - i);
  }
  data |= ((uint64_t)order) << 34 | ((uint64_t)invert) << 30;

  return data;
}

static void encode_86(subghz_secplus_v2_tx_t *instance) {
  uint32_t rolling = subghz_bits_reverse_key(instance->state.frame.cnt, 28);
  uint8_t rolling_digits[18] = {0};
  uint8_t roll_1[9] = {0};
  uint8_t roll_2[9] = {0};

  for (int8_t i = 17; i > -1; i--) {
    rolling_digits[i] = rolling % 3;
    rolling /= 3;
  }
  roll_2[8] = rolling_digits[0];
  roll_1[8] = rolling_digits[1];
  for (uint8_t i = 0; i < 4; i++) {
    roll_2[4 + i] = rolling_digits[2 + i];
    roll_1[4 + i] = rolling_digits[6 + i];
    roll_2[i] = rolling_digits[10 + i];
    roll_1[i] = rolling_digits[14 + i];
  }

  uint32_t fixed_1 = instance->state.frame.btn << 12 | instance->state.frame.serial >> 20;
  uint32_t fixed_2 = instance->state.frame.serial & 0xFFFFF;

  // recompute the nibble checksum that lives in bits 15..12 of the data word
  uint32_t data_word = instance->secplus_data & ~0xF000UL;
  uint8_t check = instance->state.frame.btn & 0x0F;
  for (uint8_t i = 0; i < 32; i += 4) {
    check ^= (data_word >> i) & 0x0F;
  }
  data_word |= (uint32_t)(check & 0x0F) << 12;
  instance->secplus_data = data_word;

  instance->secplus_packet_1 = encode_half_86(roll_1, fixed_1, (uint16_t)(data_word >> 16));
  instance->state.frame.data = encode_half_86(roll_2, fixed_2, (uint16_t)data_word);
}

static void encode(subghz_secplus_v2_tx_t *instance) {
  if (instance->state.frame.saved_button == 0)
    instance->state.frame.saved_button = instance->state.frame.btn;

  instance->state.frame.btn = instance->state.frame.saved_button;

  uint32_t fixed_1[1] = {instance->state.frame.btn << 12 | instance->state.frame.serial >> 20};
  uint32_t fixed_2[1] = {instance->state.frame.serial & 0xFFFFF};
  uint8_t rolling_digits[18] = {0};
  uint8_t roll_1[9] = {0};
  uint8_t roll_2[9] = {0};

  // Experemental case - we dont know counter size exactly, so just will be think that it is in
  // range of 0xE500000 - 0xFFFFFFF

  if ((instance->state.frame.cnt + 1) > 0xFFFFFFF) {
    instance->state.frame.cnt = 0xE500000;
  } else {
    instance->state.frame.cnt += 1;
  }
  if (instance->state.frame.cnt < 0xE500000)
    instance->state.frame.cnt = 0xE500000;

  uint32_t rolling = subghz_bits_reverse_key(instance->state.frame.cnt, 28);

  for (int8_t i = 17; i > -1; i--) {
    rolling_digits[i] = rolling % 3;
    rolling /= 3;
  }

  roll_2[8] = rolling_digits[0];
  roll_1[8] = rolling_digits[1];

  roll_2[4] = rolling_digits[2];
  roll_2[5] = rolling_digits[3];
  roll_2[6] = rolling_digits[4];
  roll_2[7] = rolling_digits[5];

  roll_1[4] = rolling_digits[6];
  roll_1[5] = rolling_digits[7];
  roll_1[6] = rolling_digits[8];
  roll_1[7] = rolling_digits[9];

  roll_2[0] = rolling_digits[10];
  roll_2[1] = rolling_digits[11];
  roll_2[2] = rolling_digits[12];
  roll_2[3] = rolling_digits[13];

  roll_1[0] = rolling_digits[14];
  roll_1[1] = rolling_digits[15];
  roll_1[2] = rolling_digits[16];
  roll_1[3] = rolling_digits[17];

  instance->secplus_packet_1 =
      SECPLUS_V2_HEADER | SECPLUS_V2_PACKET_1 | encode_half(roll_1, fixed_1[0]);
  instance->state.frame.data =
      SECPLUS_V2_HEADER | SECPLUS_V2_PACKET_2 | encode_half(roll_2, fixed_2[0]);
}

static subghz_pulse_t tx_add_duration_to_upload(subghz_manchester_encoder_result_t result) {
  subghz_pulse_t data = {.duration = 0, .level = 0};
  switch (result) {
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_LOW:
      data.duration = TIMING.te_short;
      data.level = false;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_LOW:
      data.duration = TIMING.te_long;
      data.level = false;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_LONG_HIGH:
      data.duration = TIMING.te_long;
      data.level = true;
      break;
    case SUBGHZ_MANCHESTER_ENCODER_RESULT_SHORT_HIGH:
      data.duration = TIMING.te_short;
      data.level = true;
      break;

    default:
      subghz_workspace_fault();
      break;
  }
  return subghz_pulse_make(data.level, data.duration);
}

static void tx_emit_packet(subghz_secplus_v2_tx_t *instance,
                           size_t *index,
                           uint64_t payload,
                           uint8_t payload_bits,
                           uint8_t packet_id,
                           bool long_frame) {
  subghz_manchester_encoder_state_t enc_state;
  subghz_manchester_encoder_reset(&enc_state);
  subghz_manchester_encoder_result_t result;

  if (long_frame) {
    instance->state.tx.upload[(*index)++] = subghz_pulse_make(true, TIMING.te_short);
    instance->state.tx.upload[(*index)++] = subghz_pulse_make(false, TIMING.te_long);

    const uint64_t preamble = SECPLUS_V2_86_PREAMBLE | packet_id;
    for (uint8_t i = SECPLUS_V2_86_PREAMBLE_BIT; i > 0; i--) {
      if (!subghz_manchester_encoder_advance(&enc_state, SUBGHZ_BIT(preamble, i - 1), &result)) {
        instance->state.tx.upload[(*index)++] = tx_add_duration_to_upload(result);
        subghz_manchester_encoder_advance(&enc_state, SUBGHZ_BIT(preamble, i - 1), &result);
      }
      instance->state.tx.upload[(*index)++] = tx_add_duration_to_upload(result);
    }
  }

  for (uint8_t i = payload_bits; i > 0; i--) {
    if (!subghz_manchester_encoder_advance(&enc_state, SUBGHZ_BIT(payload, i - 1), &result)) {
      instance->state.tx.upload[(*index)++] = tx_add_duration_to_upload(result);
      subghz_manchester_encoder_advance(&enc_state, SUBGHZ_BIT(payload, i - 1), &result);
    }
    instance->state.tx.upload[(*index)++] = tx_add_duration_to_upload(result);
  }

  instance->state.tx.upload[*index] =
      tx_add_duration_to_upload(subghz_manchester_encoder_finish(&enc_state));
  if (subghz_pulse_high(instance->state.tx.upload[*index])) {
    (*index)++;
  }
  instance->state.tx.upload[(*index)++] = subghz_pulse_make(
      false, (uint32_t)TIMING.te_long * (long_frame ? SECPLUS_V2_GAP_86 : SECPLUS_V2_GAP_62));
}

static bool build_waveform(subghz_secplus_v2_tx_t *instance) {
  size_t index = 0;

  const bool long_frame = (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT);
  // 86 bit frames carry a 22 bit preamble that is not part of the stored payload
  const uint8_t payload_bits = long_frame ? 64 : instance->state.frame.data_count_bit;
  const uint8_t frame_bits =
      (uint8_t)(payload_bits + (long_frame ? SECPLUS_V2_86_PREAMBLE_BIT : 0));

  const size_t size_upload =
      ((size_t)frame_bits * 2u + 2u + (long_frame ? SECPLUS_V2_86_LEAD_IN : 0u)) * 2u;
  // Not encoder.size_upload: that holds the capacity only until the first upload
  // replaces it with the length actually emitted, and an 86 bit frame that followed a
  // 62 bit one on the same encoder would then be refused a buffer it does fit in.
  if (size_upload > SECPLUS_V2_ENCODER_UPLOAD_SIZE) {
    return false;
  }

  /* Both a keypad and a remote put packet id 1 on the air first, then id 0, and
   * repeat that pair. The decoder latches id 0 and completes on id 1, so it needs one
   * frame more than it used to before a transmission of ours pairs up; every repeat
   * count in use here is well above that. */
  tx_emit_packet(instance, &index, instance->state.frame.data, payload_bits, 1, long_frame);
  tx_emit_packet(instance, &index, instance->secplus_packet_1, payload_bits, 0, long_frame);

  instance->state.tx.size_upload = index;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_secplus_v2_tx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read(&instance->state.frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if ((instance->state.frame.data_count_bit != TIMING.frame_bits) &&
        (instance->state.frame.data_count_bit != SECPLUS_V2_86_COUNT_BIT)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Secplus_packet_1", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->secplus_packet_1 = instance->secplus_packet_1 << 8 | key_data[i];
    }

    if (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT) {
      uint32_t data_word = 0;
      if (!remote_controller_86(&instance->state.frame, instance->secplus_packet_1, &data_word)) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }
      instance->secplus_data = data_word;

      uint16_t pin = pin_read(fields);
      if (pin <= SECPLUS_V2_PIN_MAX) {
        instance->secplus_data = pin_apply(instance->secplus_data, pin);
      }
      if (!subghz_fields_rewind(fields)) {
        ret = ESP_ERR_INVALID_ARG;
        break;
      }

      if (instance->state.frame.saved_button == 0)
        instance->state.frame.saved_button = instance->state.frame.btn;
      instance->state.frame.btn = instance->state.frame.saved_button;

      int32_t mult = 1;
      if (mult == -0x7FFFFFFF)
        mult = 1;
      if ((instance->state.frame.cnt + mult) > 0xFFFFFFF) {
        instance->state.frame.cnt = 0xE500000;
      } else {
        instance->state.frame.cnt += mult;
      }
      if (instance->state.frame.cnt < 0xE500000)
        instance->state.frame.cnt = 0xE500000;

      encode_86(instance);
    } else {
      remote_controller(&instance->state.frame, instance->secplus_packet_1);
      encode(instance);
    }
    if (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT) {
      instance->state.tx.repeat = SECPLUS_V2_86_REPEAT;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->state.tx.repeat, 1);
    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    // update data
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->state.frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->secplus_packet_1 >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Secplus_packet_1", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->state.tx.front = 0; // reset before start
    instance->state.tx.is_running = true;
  } while (false);

  return ret;
}

static void reset(void *context) {
  (void)context;

  // does not reset the decoder because you need to get 2 parts of the package

  // a PIN left over from a loaded file does not belong to what is about to arrive
  s_secplus_v2_pin = SECPLUS_V2_PIN_UNSET;
}

static bool check_packet(subghz_secplus_v2_rx_t *instance) {
  if (instance->state.rx.decode_count_bit == SECPLUS_V2_86_COUNT_BIT) {
    /* 86 bit frame: 22 bits of preamble (0x3C | packet id) then 64 bits of payload.
     * The decoder only ever keeps the last 64 bits, the packet id was latched
     * separately once 22 bits had been shifted in. */
    if ((instance->state.rx.decode_data >> 62) != 1)
      return false;
    if (instance->packet_id == 0) {
      instance->secplus_packet_1 = instance->state.rx.decode_data;
      instance->secplus_packet_1_count_bit = SECPLUS_V2_86_COUNT_BIT;
      return false;
    }
    return (instance->packet_id == 1) && (instance->secplus_packet_1 != 0) &&
           (instance->secplus_packet_1_count_bit == SECPLUS_V2_86_COUNT_BIT);
  }
  if ((instance->state.rx.decode_data & SECPLUS_V2_HEADER_MASK) == SECPLUS_V2_HEADER) {
    if ((instance->state.rx.decode_data & SECPLUS_V2_PACKET_MASK) == SECPLUS_V2_PACKET_1) {
      instance->secplus_packet_1 = instance->state.rx.decode_data;
      instance->secplus_packet_1_count_bit = TIMING.frame_bits;
    } else if (((instance->state.rx.decode_data & SECPLUS_V2_PACKET_MASK) == SECPLUS_V2_PACKET_2) &&
               (instance->secplus_packet_1) &&
               (instance->secplus_packet_1_count_bit == TIMING.frame_bits)) {
      return true;
    }
  }
  return false;
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_secplus_v2_rx_t *instance = context;

  subghz_manchester_event_t event = SUBGHZ_MANCHESTER_EVENT_RESET;
  switch (instance->state.rx.parser_step) {
    case SEC_PLUS_V2_RESET:
      if ((!level) && ((DURATION_DIFF(duration, TIMING.te_long * SECPLUS_V2_SYNC_62) <
                        TIMING.te_delta * SECPLUS_V2_SYNC_62_DELTA) ||
                       (DURATION_DIFF(duration, TIMING.te_long * SECPLUS_V2_SYNC_86) <
                        TIMING.te_delta * SECPLUS_V2_SYNC_86_DELTA))) {
        // Found header Security+ 2.0
        instance->state.rx.parser_step = SEC_PLUS_V2_DECODER_DATA;
        instance->state.rx.decode_data = 0;
        instance->state.rx.decode_count_bit = 0;
        instance->secplus_packet_1 = 0;
        instance->secplus_packet_1_count_bit = 0;
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_RESET,
                                  &instance->manchester_saved_state,
                                  NULL);
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                  &instance->manchester_saved_state,
                                  NULL);
        subghz_manchester_advance(instance->manchester_saved_state,
                                  SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                  &instance->manchester_saved_state,
                                  NULL);
      }
      break;
    case SEC_PLUS_V2_DECODER_DATA:
      if (!level) {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_LOW;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_LOW;
        } else if (duration >= (TIMING.te_long * 2UL + TIMING.te_delta)) {
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) ||
              (instance->state.rx.decode_count_bit == SECPLUS_V2_86_COUNT_BIT)) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;
            if (check_packet(instance)) {
              subghz_codec_emit(&instance->state);
              instance->state.rx.parser_step = SEC_PLUS_V2_RESET;
            }
          }
          if ((instance->secplus_packet_1_count_bit == SECPLUS_V2_86_COUNT_BIT) &&
              (duration > (TIMING.te_long * 1UL * SECPLUS_V2_PAIR_TIMEOUT))) {
            // a keypad half this old cannot belong to whatever arrives next. 62 bit
            // halves are left alone: they are routinely paired across repeats of the
            // same transmission, which is what carries a weak signal.
            instance->secplus_packet_1 = 0;
            instance->secplus_packet_1_count_bit = 0;
          }
          instance->state.rx.decode_data = 0;
          instance->state.rx.decode_count_bit = 0;
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_RESET,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_LONG_HIGH,
                                    &instance->manchester_saved_state,
                                    NULL);
          subghz_manchester_advance(instance->manchester_saved_state,
                                    SUBGHZ_MANCHESTER_EVENT_SHORT_LOW,
                                    &instance->manchester_saved_state,
                                    NULL);
        } else {
          instance->state.rx.parser_step = SEC_PLUS_V2_RESET;
        }
      } else {
        if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_SHORT_HIGH;
        } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
          event = SUBGHZ_MANCHESTER_EVENT_LONG_HIGH;
        } else {
          instance->state.rx.parser_step = SEC_PLUS_V2_RESET;
        }
      }
      if (event != SUBGHZ_MANCHESTER_EVENT_RESET) {
        bool data;
        bool data_ok = subghz_manchester_advance(
            instance->manchester_saved_state, event, &instance->manchester_saved_state, &data);

        if (data_ok) {
          instance->state.rx.decode_data = (instance->state.rx.decode_data << 1) | data;
          instance->state.rx.decode_count_bit++;
          // the 86 bit frame drops its preamble off the top of the accumulator,
          // so remember the packet id while it is still there
          if (instance->state.rx.decode_count_bit == SECPLUS_V2_86_PREAMBLE_BIT) {
            instance->packet_id = (uint8_t)(instance->state.rx.decode_data & 0x03);
          }
        }
      }
      break;
  }
}

static esp_err_t save(void *context, subghz_fields_t *fields) {
  subghz_secplus_v2_rx_t *instance = context;

  /* Recover the PIN before the generic block goes out. remote_controller_86() is also
   * what fills in serial, counter and button, so doing it here means a Save that never
   * passed through the info screen still stores them. */
  uint16_t pin = SECPLUS_V2_PIN_UNSET;
  if (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT) {
    uint32_t data_word = 0;
    if (remote_controller_86(&instance->state.frame, instance->secplus_packet_1, &data_word)) {
      instance->secplus_data = data_word;
      pin = pin_extract(data_word);
    }
  }

  esp_err_t ret = subghz_frame_write(&instance->state.frame, fields);

  uint8_t key_data[sizeof(uint64_t)] = {0};
  for (size_t i = 0; i < sizeof(uint64_t); i++) {
    key_data[sizeof(uint64_t) - i - 1] = (instance->secplus_packet_1 >> (i * 8)) & 0xFF;
  }

  if ((ret == ESP_OK) &&
      !subghz_fields_write_hex(fields, "Secplus_packet_1", key_data, sizeof(uint64_t))) {
    ret = ESP_ERR_INVALID_ARG;
  }

  if ((ret == ESP_OK) && (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT)) {
    /* Written last so it stays on the last line of the file: it is the one field a
     * user edits by hand, and the PIN app updates it in place. A PIN that cannot be
     * read stays blank, for the user or the PIN app to fill in. */
    subghz_text_t *pin_str = subghz_text_alloc();
    if (pin <= SECPLUS_V2_PIN_MAX)
      subghz_text_printf(pin_str, "%04u", pin);
    if (!subghz_fields_write_string(fields, "Pin", pin_str->text)) {
      ret = ESP_ERR_INVALID_ARG;
    }
  }

  return ret;
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_secplus_v2_rx_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  // drop the previous signal's PIN first, so no exit from here can leave it standing
  s_secplus_v2_pin = SECPLUS_V2_PIN_UNSET;
  do {
    ret = subghz_frame_read(&instance->state.frame, fields);
    if (ret != ESP_OK) {
      break;
    }
    if ((instance->state.frame.data_count_bit != TIMING.frame_bits) &&
        (instance->state.frame.data_count_bit != SECPLUS_V2_86_COUNT_BIT)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    if (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT) {
      s_secplus_v2_pin = pin_read(fields);
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Secplus_packet_1", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->secplus_packet_1 = instance->secplus_packet_1 << 8 | key_data[i];
    }
  } while (false);

  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_secplus_v2_rx_t *instance = context;

  if (instance->state.frame.data_count_bit == SECPLUS_V2_86_COUNT_BIT) {
    uint32_t data_word = 0;
    bool ok = remote_controller_86(&instance->state.frame, instance->secplus_packet_1, &data_word);
    instance->secplus_data = data_word;

    // a loaded file's "Pin" wins, otherwise use the one the frame itself carries
    uint16_t pin = s_secplus_v2_pin;
    if (pin > SECPLUS_V2_PIN_MAX)
      pin = pin_extract(data_word);
    if (ok && (pin <= SECPLUS_V2_PIN_MAX)) {
      subghz_text_cat_printf(output,
                             /* The Save button occupies the bottom right 12 rows, so the last line
                              * has to stay short. Cnt moves up next to Sn to make room for Pin. */
                             "%s %db\r\n"
                             "Pk1:%lX%08lX\r\n"
                             "Pk2:%lX%08lX\r\n"
                             "Sn:%08lX Cnt:%07lX\r\n"
                             "Btn:%01X  Pin:%04u\r\n",
                             instance->state.frame.protocol_name,
                             instance->state.frame.data_count_bit,
                             (uint32_t)(instance->secplus_packet_1 >> 32),
                             (uint32_t)instance->secplus_packet_1,
                             (uint32_t)(instance->state.frame.data >> 32),
                             (uint32_t)instance->state.frame.data,
                             instance->state.frame.serial,
                             instance->state.frame.cnt,
                             instance->state.frame.btn,
                             pin);
    } else {
      subghz_text_cat_printf(output,
                             "%s %db\r\n"
                             "Pk1:%lX%08lX\r\n"
                             "Pk2:%lX%08lX\r\n"
                             "Sn:%08lX Cnt:%07lX\r\n"
                             "Btn:%01X  Pin:----\r\n",
                             instance->state.frame.protocol_name,
                             instance->state.frame.data_count_bit,
                             (uint32_t)(instance->secplus_packet_1 >> 32),
                             (uint32_t)instance->secplus_packet_1,
                             (uint32_t)(instance->state.frame.data >> 32),
                             (uint32_t)instance->state.frame.data,
                             instance->state.frame.serial,
                             instance->state.frame.cnt,
                             instance->state.frame.btn);
    }
    return;
  }

  remote_controller(&instance->state.frame, instance->secplus_packet_1);

  // need to research or practice check how much bits in counter

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Pk1:0x%lX%08lX\r\n"
                         "Pk2:0x%lX%08lX\r\n"
                         "Sn:0x%08lX  Btn:0x%01X\r\n"
                         "Cnt:%07lX\r\n",

                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)(instance->secplus_packet_1 >> 32),
                         (uint32_t)instance->secplus_packet_1,
                         (uint32_t)(instance->state.frame.data >> 32),
                         (uint32_t)instance->state.frame.data,
                         instance->state.frame.serial,
                         instance->state.frame.btn,
                         instance->state.frame.cnt);
}

const subghz_codec_ops_t g_subghz_secplus_v2 = {
    .decoder_size = sizeof(subghz_secplus_v2_rx_t),
    .encoder_size = sizeof(subghz_secplus_v2_tx_t),
    .capacity = SECPLUS_V2_ENCODER_UPLOAD_SIZE,
    .repeat = 3,
    .reset = reset,
    .feed = feed,
    .save = save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
