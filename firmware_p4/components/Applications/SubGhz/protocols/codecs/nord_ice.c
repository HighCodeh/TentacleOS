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
// Upstream 4670a4cbe84a, lib/subghz/protocols/nord_ice.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_NORD_ICE";

#define NORD_ICE_COUNT_BIT 33

static const subghz_timing_t TIMING = {
    // Measured off six captures of one remote: the bit period holds at 1030us, split
    // roughly a quarter / three quarters, and the two gaps are not multiples of either half
    .te_short = 270,
    .te_long = 760,
    .te_delta = 150,
    .frame_bits = NORD_ICE_COUNT_BIT,
};

#define NORD_ICE_FRAME_FLAG (1ULL << 14)

#define NORD_ICE_GAP_FLAGGED 8980
#define NORD_ICE_GAP_PLAIN   7440
#define NORD_ICE_GAP_DELTA   (TIMING.te_delta * 3)

#define NORD_ICE_UPLOAD_SIZE (NORD_ICE_COUNT_BIT * 2 * 2)

#define NORD_ICE_BTN_SHIFT 9
#define NORD_ICE_BTN_MASK  (0xFULL << NORD_ICE_BTN_SHIFT)

typedef enum {
  NORD_ICE_RESET = 0,
  NORD_ICE_SAVE_DURATION,
  NORD_ICE_CHECK_DURATION,
} subghz_nord_ice_decoder_step_t;

static void
tx_add_frame(subghz_codec_state_t *instance, uint64_t data, uint32_t gap, size_t *index) {
  size_t index_local = *index;

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    // The last bit has no low half of its own, the gap closing the frame stands in for it
    const bool is_last = (i == 1);
    if (SUBGHZ_BIT(data, i - 1)) {
      instance->tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index_local++] =
          subghz_pulse_make(false, is_last ? gap : (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index_local++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index_local++] =
          subghz_pulse_make(false, is_last ? gap : (uint32_t)TIMING.te_long);
    }
  }

  *index = index_local;
}

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  instance->frame.btn = instance->frame.saved_button;

  // Only the button bits move - serial and the frame field stay as they came off the air
  instance->frame.data = (instance->frame.data & ~NORD_ICE_BTN_MASK) |
                         ((uint64_t)(instance->frame.btn & 0xF) << NORD_ICE_BTN_SHIFT);

  size_t index = 0;

  // One repeat of the upload is the pair the remote sends, so repeating it reproduces a hold
  tx_add_frame(instance, instance->frame.data | NORD_ICE_FRAME_FLAG, NORD_ICE_GAP_FLAGGED, &index);
  tx_add_frame(instance, instance->frame.data, NORD_ICE_GAP_PLAIN, &index);

  instance->tx.size_upload = index;
  return true;
}

static void check_remote_controller(subghz_frame_t *instance) {
  // Whichever frame of the pair was captured, the key is the one without the flag
  instance->data &= ~NORD_ICE_FRAME_FLAG;
  instance->serial = (instance->data >> 15) << 9 |
                     (instance->data & 0x1FF); // 27 bits for serial, split by the middle field
  // One hot - one bit per button, which is all four of them on the remotes seen. Bit 13,
  // the low half of the frame field, sits above it and is 1 on every frame of every button
  instance->btn = (instance->data >> NORD_ICE_BTN_SHIFT) & 0xF; // 4 bits for button
  if (instance->saved_button == 0)
    instance->saved_button = instance->btn;
  // Four buttons, so OK plus three arrows covers every one of them
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  subghz_codec_state_t *instance = context;
  esp_err_t ret = ESP_ERR_INVALID_ARG;
  do {
    ret = subghz_frame_read_bits(&instance->frame, fields, TIMING.frame_bits);
    if (ret != ESP_OK) {
      break;
    }

    subghz_fields_read_uint32(fields, "Repeat", &instance->tx.repeat, 1);

    // Splits the fields out, and clears the flag off a key saved by an older build
    check_remote_controller(&instance->frame);
    build_waveform(instance);

    // Write the key the chosen button produced back, so saving keeps what was sent
    if (!subghz_fields_rewind(fields)) {
      break;
    }
    uint8_t key_data[sizeof(uint64_t)] = {0};
    for (size_t i = 0; i < sizeof(uint64_t); i++) {
      key_data[sizeof(uint64_t) - i - 1] = (instance->frame.data >> (i * 8)) & 0xFF;
    }
    if (!subghz_fields_update_hex(fields, "Key", key_data, sizeof(uint64_t))) {
      break;
    }

    instance->tx.is_running = true;
  } while (false);

  return ret;
}

static bool is_gap(uint32_t duration) {
  return (DURATION_DIFF(duration, NORD_ICE_GAP_PLAIN) < NORD_ICE_GAP_DELTA) ||
         (DURATION_DIFF(duration, NORD_ICE_GAP_FLAGGED) < NORD_ICE_GAP_DELTA);
}

static void feed(void *context, bool level, volatile uint32_t duration) {
  subghz_codec_state_t *instance = context;

  // Nord ICE Decoder
  // 2026.03 - @xMasterX (MMX)

  // Key samples

  //                       Serial        Frame Btn  Serial
  // 0x9467288A btn 1 = 010010100011001110  01  0100 010001010
  // 0x9467308A btn 2 = 010010100011001110  01  1000 010001010
  // 0x9467228A btn 3 = 010010100011001110  01  0001 010001010
  // 0x9467248A btn 4 = 010010100011001110  01  0010 010001010

  // The button is one hot, one bit per button, and bits 14..13 are the frame field: the
  // other frame of each pair is the same bits with 11 there, so on air the four also go
  // out as 0x9467688A, 0x9467708A, 0x9467628A and 0x9467648A. Files saved by an older
  // build hold whichever of the two was received.

  switch (instance->rx.parser_step) {
    case NORD_ICE_RESET:
      if ((!level) && is_gap(duration)) {
        // Found GAP
        instance->rx.decode_data = 0;
        instance->rx.decode_count_bit = 0;
        instance->rx.parser_step = NORD_ICE_SAVE_DURATION;
      }
      break;
    case NORD_ICE_SAVE_DURATION:
      if (level) {
        instance->rx.te_last = duration;
        instance->rx.parser_step = NORD_ICE_CHECK_DURATION;
      } else {
        instance->rx.parser_step = NORD_ICE_RESET;
      }
      break;
    case NORD_ICE_CHECK_DURATION:
      if (!level) {
        // Bit 0 is short and long timing = 270us HIGH (te_last) and 760us LOW
        if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 0);
          instance->rx.parser_step = NORD_ICE_SAVE_DURATION;
          // Bit 1 is long and short timing = 760us HIGH (te_last) and 270us LOW
        } else if ((DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->rx, 1);
          instance->rx.parser_step = NORD_ICE_SAVE_DURATION;
        } else if (
            // End of the key
            is_gap(duration)) {
          // Found next GAP, the last bit is left with its HIGH half only
          if (DURATION_DIFF(instance->rx.te_last, TIMING.te_short) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 0);
          } else if (DURATION_DIFF(instance->rx.te_last, TIMING.te_long) < TIMING.te_delta) {
            subghz_bits_add_bit(&instance->rx, 1);
          }
          // If got 33 bits key reading is finished
          if (instance->rx.decode_count_bit == TIMING.frame_bits) {
            // Drop the flag before the hash is taken off decode_data, so the two frames
            // of a pair come out as one entry in the read list instead of two
            instance->rx.decode_data &= ~NORD_ICE_FRAME_FLAG;
            instance->frame.data = instance->rx.decode_data;
            instance->frame.data_count_bit = instance->rx.decode_count_bit;
            subghz_codec_emit(instance);
          }
          // This gap opens the next frame too - the pair goes out back to back, so
          // going back to Reset here would throw away every second frame
          instance->rx.decode_data = 0;
          instance->rx.decode_count_bit = 0;
          instance->rx.parser_step = NORD_ICE_SAVE_DURATION;
        } else {
          instance->rx.parser_step = NORD_ICE_RESET;
        }
      } else {
        instance->rx.parser_step = NORD_ICE_RESET;
      }
      break;
  }
}

static void describe(void *context, subghz_text_t *output) {
  subghz_codec_state_t *instance = context;

  check_remote_controller(&instance->frame);

  uint64_t code_found_reverse =
      subghz_bits_reverse_key(instance->frame.data, instance->frame.data_count_bit);

  subghz_text_cat_printf(output,
                         "%s %db\r\n"
                         "Key: 0x%08llX\r\n"
                         "Yek: 0x%08llX\r\n"
                         "Serial: 0x%07lX\r\n"
                         "Btn: %01X",
                         instance->frame.protocol_name,
                         instance->frame.data_count_bit,
                         (uint64_t)(instance->frame.data & 0xFFFFFFFFF),
                         (code_found_reverse & 0xFFFFFFFFF),
                         instance->frame.serial,
                         instance->frame.btn);
}

const subghz_codec_ops_t g_subghz_nord_ice = {
    .timing = &TIMING,
    .decoder_size = sizeof(subghz_codec_state_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = NORD_ICE_UPLOAD_SIZE,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .describe = describe,
    .prepare = prepare,
};
