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
// Upstream 4670a4cbe84a, lib/subghz/protocols/belkorn.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_BELKORN";

static const subghz_timing_t TIMING = {
    .te_short = 481,
    .te_long = 962,
    .te_delta = 180,
    .frame_bits = 118,
};

#define BELKORN_GAP_MIN 2500
#define BELKORN_SYNC    0x801ULL

#define BELKORN_L24_MASK   0xFFFFFFUL
#define BELKORN_STEP_A     0x810UL    /* L24 per counter pair, format A */
#define BELKORN_STEP_B     0x1028UL   /* L24 per counter pair, format B */
#define BELKORN_WRAP_A     0x1C282CUL /* L24 per counter byte wrap, format A */
#define BELKORN_WRAP_B     0x80800UL  /* L24 per b6 wrap, format B */
#define BELKORN_B3_STEP_A  0x10       /* b3 per counter pair, format A */
#define BELKORN_B34_WRAP_B 0x108      /* (b3,b4) as 16 bit LE per b6 wrap, format B */
#define BELKORN_B6_BIAS    0xBA       /* format B: b6 = counter low byte + bias */
#define BELKORN_B4_BASE    0x5A       /* format B: b4 at counter 0, protocol wide */
#define BELKORN_L24_AB     0x0748CCUL /* L24 at counter 0: format B minus format A */
#define BELKORN_B3_AB      0x30       /* b3 at counter 0: format A minus format B */
#define BELKORN_L24_ORIGIN 0x0000E0UL /* low byte of L24 at counter 0, protocol wide */

#define BELKORN_CNT_MASK     0xFFFFU
#define BELKORN_FRAME_LEVELS 120 /* 118 bits, one pulse each, plus trailing mark and gap */
#define BELKORN_FRAME_REPEAT 3   /* x the encoder repeat count, to match the remote's ~9 */
#define BELKORN_UPLOAD_SIZE  (BELKORN_FRAME_REPEAT * BELKORN_FRAME_LEVELS)

typedef enum {
  BELKORN_RESET = 0,
  BELKORN_DATA,
} subghz_belkorn_decoder_step_t;

typedef struct {
  uint8_t serial_high;
  uint32_t initial_l24;
  uint8_t initial_b3;
} subghz_belkorn_origin_t;

/* The 118 frame bits are stored MSB first, bits 0..63 in data and 64..117 in data_2. */
static uint32_t get(uint64_t data, uint64_t data_2, uint8_t pos, uint8_t len) {
  const uint64_t mask = ((uint64_t)1 << len) - 1;
  return (pos + len <= 64) ? (uint32_t)((data >> (64 - pos - len)) & mask)
                           : (uint32_t)((data_2 >> (118 - pos - len)) & mask);
}

static void put(uint8_t serial_hi,
                uint32_t serial,
                uint32_t l24,
                uint8_t b3,
                uint8_t b4,
                uint8_t b5,
                uint8_t b6,
                uint8_t c,
                uint8_t btn,
                uint64_t *data,
                uint64_t *data_2) {
  *data = (BELKORN_SYNC << 52) | ((uint64_t)(serial_hi & 0xF) << 48) | ((uint64_t)serial << 16) |
          (uint64_t)((l24 & 0xFF) << 8) | (uint64_t)((l24 >> 8) & 0xFF);
  *data_2 = ((uint64_t)((l24 >> 16) & 0xFF) << 46) | ((uint64_t)b3 << 38) | ((uint64_t)b4 << 30) |
            ((uint64_t)b5 << 22) | ((uint64_t)b6 << 14) | ((uint64_t)c << 6) | (btn & 0x3F);
}

/* Format B's b6 is the counter low byte plus a bias, so it wraps once per lap plus once more
 * inside the lap already in progress. */
static uint16_t b6_wraps(uint16_t n) {
  return (n >> 8) + (((n & 0xFF) > 0x45) ? 1 : 0);
}

/* Format B's L24 carries a periodic offset that is additive over the set bits of the counter
 * high byte, each bit contributing a fixed pair of terms gated by one bit of the low byte.
 * The rows for bits 0..2 are measured; bits 3..7 need a remote past 2048 presses and follow
 * the same law. */
static uint32_t jitter(uint8_t lap, uint8_t c) {
  const uint16_t v = (uint16_t)((c >> 1) - 3);
  uint32_t jitter = (uint32_t)lap << 21;
  for (uint8_t i = 0; i < 8; i++) {
    if (!((lap >> i) & 1)) {
      continue;
    }
    if (!((v >> (i + 1)) & 1)) {
      jitter += 257UL << (5 + i);
    }
    if (i && !((v >> (i - 1)) & 1)) {
      jitter += 1UL << (3 + i);
    }
  }
  return jitter;
}

static void make_frame(const subghz_belkorn_origin_t *origin,
                       uint32_t serial,
                       uint16_t n,
                       uint8_t btn,
                       uint64_t *data,
                       uint64_t *data_2) {
  const uint8_t c = n & 0xFF;
  const uint8_t lap = n >> 8;
  const uint16_t k = n >> 1;

  if (c & 1) {
    const uint16_t wraps = b6_wraps(n);
    const uint32_t l24 = (origin->initial_l24 + BELKORN_L24_AB + (uint32_t)k * BELKORN_STEP_B -
                          (uint32_t)wraps * BELKORN_WRAP_B + jitter(lap, c)) &
                         BELKORN_L24_MASK;
    const uint16_t b34 = (uint16_t)((((uint16_t)BELKORN_B4_BASE << 8) |
                                     (uint8_t)(origin->initial_b3 - BELKORN_B3_AB)) +
                                    wraps * BELKORN_B34_WRAP_B);
    put(origin->serial_high,
        serial,
        l24,
        b34 & 0xFF,
        b34 >> 8,
        lap,
        (uint8_t)(c + BELKORN_B6_BIAS),
        c,
        btn,
        data,
        data_2);
  } else {
    const uint32_t l24 =
        (origin->initial_l24 + (uint32_t)k * BELKORN_STEP_A + (uint32_t)lap * BELKORN_WRAP_A) &
        BELKORN_L24_MASK;
    put(origin->serial_high,
        serial,
        l24,
        (uint8_t)(origin->initial_b3 + k * BELKORN_B3_STEP_A),
        c,
        lap,
        lap,
        c,
        btn,
        data,
        data_2);
  }
}

/* Reads the serial, press counter and button out of the stored frame, and solves back the
 * per-remote origin the generator needs. An odd counter low byte means format B, whose origin
 * differs from format A's by two fixed offsets. */
static void check_remote_controller(subghz_frame_t *instance, subghz_belkorn_origin_t *origin) {
  const uint64_t data = instance->data;
  const uint64_t data_2 = instance->data_2;

  origin->serial_high = get(data, data_2, 12, 4);
  instance->serial = get(data, data_2, 16, 32);
  instance->btn = get(data, data_2, 112, 6);

  const uint32_t l24 =
      get(data, data_2, 48, 8) | (get(data, data_2, 56, 8) << 8) | (get(data, data_2, 64, 8) << 16);
  const uint8_t b3 = get(data, data_2, 72, 8);
  const uint8_t b4 = get(data, data_2, 80, 8);
  const uint8_t b5 = get(data, data_2, 88, 8);
  const uint8_t b6 = get(data, data_2, 96, 8);
  const uint8_t c = get(data, data_2, 104, 8);

  const uint16_t n = (uint16_t)(((uint16_t)((c & 1) ? b5 : b6) << 8) | c);
  instance->cnt = n;

  if (c & 1) {
    const uint16_t wraps = b6_wraps(n);
    origin->initial_l24 = (l24 - (uint32_t)(n >> 1) * BELKORN_STEP_B +
                           (uint32_t)wraps * BELKORN_WRAP_B - jitter(n >> 8, c) - BELKORN_L24_AB) &
                          BELKORN_L24_MASK;
    origin->initial_b3 =
        (uint8_t)((((uint16_t)b3 | (uint16_t)b4 << 8) - wraps * BELKORN_B34_WRAP_B) +
                  BELKORN_B3_AB);
  } else {
    origin->initial_l24 =
        (l24 - (uint32_t)(n >> 1) * BELKORN_STEP_A - (uint32_t)(n >> 8) * BELKORN_WRAP_A) &
        BELKORN_L24_MASK;
    origin->initial_b3 = (uint8_t)(b3 - (n >> 1) * BELKORN_B3_STEP_A);
  }
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
}

static void encoder_get_upload(
    subghz_codec_state_t *instance, size_t *index, uint64_t data, uint64_t data_2, uint32_t gap) {
  size_t index_local = *index;

  // One bit per pulse, on marks and spaces alike: te_short is 0, te_long is 1
  for (uint8_t i = 0; i < TIMING.frame_bits; i++) {
    const bool set = (i < 64) ? SUBGHZ_BIT(data, 63 - i) : SUBGHZ_BIT(data_2, 117 - i);
    instance->tx.upload[index_local++] =
        subghz_pulse_make((i & 1) == 0, set ? (uint32_t)TIMING.te_long : (uint32_t)TIMING.te_short);
  }
  // Trailing mark, the one pulse the remote sends at either width
  instance->tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
  instance->tx.upload[index_local++] = subghz_pulse_make(false, gap);

  *index = index_local;
}

static void encoder_prepare_packets(subghz_codec_state_t *instance) {
  subghz_belkorn_origin_t origin;
  check_remote_controller(&instance->frame, &origin);

  // Counter increment

  instance->frame.cnt += 1;
  instance->frame.cnt &= BELKORN_CNT_MASK;

  instance->frame.btn = instance->frame.saved_button ? instance->frame.saved_button : 1;

  /* One click is one frame at one counter value, which the remote repeats for as long as
   * it transmits. Whether that frame is format A or B falls out of the counter parity. */
  const uint16_t n = (uint16_t)instance->frame.cnt;
  const uint32_t gap = (uint32_t)TIMING.te_short * 16;
  size_t index = 0;
  uint64_t data = 0;
  uint64_t data_2 = 0;

  make_frame(&origin, instance->frame.serial, n, instance->frame.btn, &data, &data_2);
  for (uint8_t i = 0; i < BELKORN_FRAME_REPEAT; i++) {
    encoder_get_upload(instance, &index, data, data_2, gap);
  }

  // Saving after a send keeps the counter that was just sent
  instance->frame.data = data;
  instance->frame.data_2 = data_2;

  instance->tx.size_upload = index;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t res = ESP_ERR_INVALID_ARG;
  do {
    if (ESP_OK != subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits)) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->frame.data_2 = 0;
    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->frame.data_2 = instance->frame.data_2 << 8 | key_data[i];
    }

    encoder_prepare_packets(instance);

    if (!subghz_fields_rewind(fields)) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data_2 >> i * 8) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->tx.is_running = true;

    res = ESP_OK;
  } while (false);

  return res;
}

/* Both formats of one press carry the same press counter, so hashing the decoded fields keeps
 * the pair as a single entry in the history instead of two. */

static bool frame_valid(uint64_t data, uint64_t data_2) {
  const uint8_t btn = data_2 & 0x3F;
  return ((data >> 52) == BELKORN_SYNC) && (btn != 0) && ((btn & (btn - 1)) == 0);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_codec_state_t *instance = context;

  switch (instance->rx.step) {
    case BELKORN_RESET:
      if ((!level) && (duration >= BELKORN_GAP_MIN)) {
        instance->rx.bits = 0;
        instance->rx.bit_count = 0;
        instance->rx.step = BELKORN_DATA;
      }
      break;
    case BELKORN_DATA:
      // Bits alternate mark and space, so a level out of turn means the frame was broken
      if (level != ((instance->rx.bit_count & 1) == 0)) {
        instance->rx.step = BELKORN_RESET;
        break;
      }
      if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
        subghz_bits_add_bit(&instance->rx, 0);
      } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
        subghz_bits_add_bit(&instance->rx, 1);
      } else {
        instance->rx.step = BELKORN_RESET;
        break;
      }

      if (instance->rx.bit_count == 64) {
        instance->frame.data = instance->rx.bits;
        instance->rx.bits = 0;
      } else if (instance->rx.bit_count == TIMING.frame_bits) {
        instance->frame.data_2 = instance->rx.bits;
        instance->frame.data_count_bit = instance->rx.bit_count;
        instance->rx.step = BELKORN_RESET;

        if (frame_valid(instance->frame.data, instance->frame.data_2)) {
          subghz_codec_emit(instance);
        }
      }
      break;
  }
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;

  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }
    if (!subghz_fields_rewind(fields)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    if (!subghz_fields_read_hex(fields, "Data", key_data, sizeof(uint64_t))) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }

    instance->frame.data_2 = 0;
    for (uint8_t i = 0; i < sizeof(uint64_t); i++) {
      instance->frame.data_2 = instance->frame.data_2 << 8 | key_data[i];
    }
  } while (false);
  return ret;
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  subghz_belkorn_origin_t origin;
  check_remote_controller(&instance->frame, &origin);

  subghz_text_printf(output,
                     "%s %db\r\n"
                     "Key:%lX%08lX\r\n"
                     "Key2:%lX%08lX\r\n"
                     "Sn:%01X%08lX Btn:%02X\r\n"
                     "Cnt:%04lX",
                     instance->frame.protocol_name,
                     instance->frame.data_count_bit,
                     (uint32_t)(instance->frame.data >> 32),
                     (uint32_t)(instance->frame.data & 0xFFFFFFFF),
                     (uint32_t)(instance->frame.data_2 >> 32),
                     (uint32_t)(instance->frame.data_2 & 0xFFFFFFFF),
                     origin.serial_high,
                     instance->frame.serial,
                     instance->frame.btn,
                     instance->frame.cnt);
}

static void init_rx(void *context, subghz_keys_t *keys) {
  (void)keys;
  subghz_codec_state_t *instance = context;
  instance->rx.step = BELKORN_RESET;
}

const subghz_codec_ops_t g_subghz_belkorn = {
    .decoder_size = sizeof(subghz_codec_state_t),
    .init_rx = init_rx,
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = BELKORN_UPLOAD_SIZE,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save_pair,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
