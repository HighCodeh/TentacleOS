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
// Upstream 4670a4cbe84a, lib/subghz/protocols/telcoma_edge.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_TELCOMA_EDGE";

/* Upload buffer capacity (subghz_pulse_t entries). Worst case is a 33-bit
 * channel frame: 33*2 half-bits + 1 stop + 1 guard gap = 68, well under this. */
#define TELCOMA_EDGE_UPLOAD_SIZE 128

/*
 * Timing + framing constants, taken from real captures and validated in a
 * Python reference decoder before this port (9/9 frames -> 0xFF309FC0).
 * te_delta is deliberately wide because the half-bit is long and the cheap
 * remote's timing jitters a fair bit. Tune against your own .sub if needed.
 */
static const subghz_timing_t TIMING = {
    .te_short = 1270,
    .te_long = 2540,
    .te_delta = 520,
    .frame_bits = 32,
};

typedef struct {
  subghz_codec_state_t state;
  bool half_pending; /* a half-bit sample is buffered, awaiting its pair */
  bool half_level;   /* level of the buffered half-bit */
} subghz_telcoma_edge_rx_t;

/* ------------------------------- decoder -------------------------------- */

static void reset(void *context) {
  subghz_telcoma_edge_rx_t *instance = context;
  instance->state.rx.decode_data = 0;
  instance->state.rx.decode_count_bit = 0;
  instance->half_pending = false;
}

/*
 * Manchester decode without the firmware's subghz_manchester_advance state machine:
 * expand each pulse into half-bit samples (TE -> one sample, 2*TE -> two
 * samples of the same level) and pair consecutive samples. A high->low pair
 * is a 1, low->high is a 0; a same-level pair is a phase violation and is
 * dropped. Pairing re-aligns at every inter-frame gap. This mirrors the Python
 * reference decoder that was validated against real captures (-> 0xFF309FC0),
 * which the firmware's subghz_manchester_advance did NOT reproduce here.
 *
 * POLARITY: high->low = 1 yields the validated 0xFF309FC0. If a build ever
 * decodes the bitwise complement (0x00CF603F), swap the two bit assignments
 * below.
 */
static void rx_add_half(subghz_telcoma_edge_rx_t *instance, bool level) {
  if (!instance->half_pending) {
    instance->half_pending = true;
    instance->half_level = level;
    return;
  }
  instance->half_pending = false;
  if (instance->half_level && !level) {
    subghz_bits_add_bit(&instance->state.rx, 1); /* high -> low = 1 */
  } else if (!instance->half_level && level) {
    subghz_bits_add_bit(&instance->state.rx, 0); /* low -> high = 0 */
  }
  /* same-level pair: phase violation, emit no bit (matches the reference) */
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_telcoma_edge_rx_t *instance = context;

  if (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta) {
    rx_add_half(instance, level);
  } else if (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta) {
    rx_add_half(instance, level);
    rx_add_half(instance, level);
  } else {
    /* End of a burst (inter-frame gap): publish a complete frame.
     *
     * Channel framing (derived from clean multi-channel captures): the gate
     * channel decodes as 32 Manchester bits; every other channel carries a
     * one-hot marker that adds one bit, so it decodes as 33 bits. Normalise
     * both to a canonical 32-bit key (drop the extra trailing bit on 33-bit
     * frames) so data/count stay uniform; the channel then lives in the low
     * bits. The encoder reverses this exactly (see get_upload). */
    uint32_t count = instance->state.rx.decode_count_bit;
    if (count == 32 || count == 33) {
      uint32_t key = (count == 33) ? (uint32_t)(instance->state.rx.decode_data >> 1)
                                   : (uint32_t)instance->state.rx.decode_data;
      /* Reject noise/partial frames: a valid frame starts with 0xFF. */
      if ((key >> 24) == 0xFF) {
        instance->state.frame.data = key;
        instance->state.frame.data_count_bit = TIMING.frame_bits;
        subghz_codec_emit(&instance->state);
      }
    }
    instance->state.rx.decode_data = 0;
    instance->state.rx.decode_count_bit = 0;
    instance->half_pending = false;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_telcoma_edge_rx_t *instance = context;
  uint32_t data = (uint32_t)(instance->state.frame.data & 0xFFFFFFFF);
  uint32_t payload = data & 0xFFFFFF; /* 24-bit, 0xFF preamble stripped */
  /* Canonical 32-bit key layout: payload[23:3] = per-remote serial/address,
   * payload[2:0] = one-hot channel select (gate = 0, others = 0x1/0x2/0x4).
   * The channel is a position-encoded one-hot marker on the wire that the
   * decoder folds into these low bits (and the encoder restores). */
  uint32_t serial = (payload >> 3) & 0x1FFFFF;
  uint8_t channel = payload & 0x07;
  subghz_text_cat_printf(output,
                         "Telcoma/Cardin\nEDGE %db\r\n"
                         "Key:0x%08lX\r\n"
                         "Serial:0x%05lX\r\n"
                         "Ch:0x%01X\r\n",
                         instance->state.frame.data_count_bit,
                         (unsigned long)data,
                         (unsigned long)serial,
                         channel);
}

/* ------------------------------- encoder -------------------------------- */

static bool build_waveform(subghz_codec_state_t *instance) {
  size_t index = 0;
  uint32_t te = TIMING.te_short;

  /* Channel-aware reconstruction (validated to reproduce every captured
   * channel pulse-for-pulse):
   *   - gate (channel field 0): 32 Manchester bits + 1 HIGH stop half-bit.
   *   - any other channel:      33 Manchester bits (key << 1), NO stop.
   * The << 1 restores the on-wire one-hot channel marker that the decoder
   * folded into the canonical key's low bits. */
  uint32_t key = (uint32_t)(instance->frame.data & 0xFFFFFFFF);
  uint8_t channel = key & 0x07;
  uint64_t value;
  uint8_t nbits;
  bool add_stop;
  if (channel == 0) {
    value = key;
    nbits = 32;
    add_stop = true;
  } else {
    value = (uint64_t)key << 1;
    nbits = 33;
    add_stop = false;
  }

  /* Worst case: 2 half-bits per bit + 1 stop half-bit + 1 guard gap.
   * Coalescing (below) only reduces this, so this is a safe upper bound. */
  if ((size_t)(nbits * 2 + 2) > TELCOMA_EDGE_UPLOAD_SIZE) {
    return false;
  }

  /* Emit a half-bit at the given level, COALESCING with the previous entry
   * when the level matches. Manchester naturally produces 2*TE runs at
   * same-bit boundaries; merging them reproduces the exact waveform that
   * was verified on hardware (a strictly level-alternating upload). */
#define TELCOMA_EDGE_PUSH(lvl)                                                     \
  do {                                                                             \
    if (index > 0 && subghz_pulse_high(instance->tx.upload[index - 1]) == (lvl)) { \
      instance->tx.upload[index - 1] =                                             \
          subghz_pulse_make((lvl), instance->tx.upload[index - 1].duration + te);  \
    } else {                                                                       \
      instance->tx.upload[index++] = subghz_pulse_make((lvl), te);                 \
    }                                                                              \
  } while (0)

  for (int i = nbits - 1; i >= 0; i--) {
    uint8_t bit = (value >> i) & 1;
    if (bit) {
      /* 1 -> high, then low (matches the validated decoder convention) */
      TELCOMA_EDGE_PUSH(true);
      TELCOMA_EDGE_PUSH(false);
    } else {
      /* 0 -> low, then high */
      TELCOMA_EDGE_PUSH(false);
      TELCOMA_EDGE_PUSH(true);
    }
  }
  if (add_stop) {
    /* Trailing HIGH stop half-bit — only the gate channel carries it; it
     * completes the gate's 65-half-bit frame and is REQUIRED there (a frame
     * without it was rejected by the gate, verified on hardware). */
    TELCOMA_EDGE_PUSH(true);
  }
#undef TELCOMA_EDGE_PUSH

  /* inter-frame guard (~4 * TE low), matches the gap seen between bursts */
  instance->tx.upload[index++] = subghz_pulse_make(false, te * 4);

  instance->tx.size_upload = index;
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK)
      break;

    if (!build_waveform(instance)) {
      ret = ESP_ERR_INVALID_ARG;
      break;
    }
    instance->tx.front = 0;
    instance->tx.is_running = true;
  } while (false);
  return ret;
}

const subghz_codec_ops_t g_subghz_telcoma_edge = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_telcoma_edge_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = TELCOMA_EDGE_UPLOAD_SIZE,
    .repeat = 6,
    .reset = reset,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
