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
// Upstream 4670a4cbe84a, lib/subghz/protocols/honeywell_wdb.c.
// Modified for TentacleOS on 2026-12-23 and 2026-12-24.
// See docs/SubGhz/codecs.md#credits and the adjacent LICENSE.

#include "../subghz_codec.h"

static const char *TAG __attribute__((unused)) = "SUBGHZ_HONEYWELL_WDB";

/*
 *
 * https://github.com/klohner/honeywell-wireless-doorbell
 *
 */

static const subghz_timing_t TIMING = {
    .te_short = 160,
    .te_long = 320,
    .te_delta = 60,
    .frame_bits = 48,
};

typedef struct {
  subghz_codec_state_t state;
  const char *device_type;
  const char *alert;
  uint8_t secret_knock;
  uint8_t relay;
  uint8_t lowbat;
} subghz_honeywell_wdb_rx_t;

typedef enum {
  HONEYWELL_WDB_RESET = 0,
  HONEYWELL_WDB_FOUND_START_BIT,
  HONEYWELL_WDB_SAVE_DURATION,
  HONEYWELL_WDB_CHECK_DURATION,
} subghz_honeywell_wdb_decoder_step_t;

static bool build_waveform(void *context) {
  subghz_codec_state_t *instance = context;

  size_t index = 0;
  size_t size_upload = (instance->frame.data_count_bit * 2) + 2;
  if (size_upload > instance->tx.size_upload)
    return false;
  instance->tx.size_upload = size_upload;

  instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short * 3);

  for (uint8_t i = instance->frame.data_count_bit; i > 0; i--) {
    if (SUBGHZ_BIT(instance->frame.data, i - 1)) {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_long);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_short);
    } else {
      instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short);
      instance->tx.upload[index++] = subghz_pulse_make(false, (uint32_t)TIMING.te_long);
    }
  }
  instance->tx.upload[index++] = subghz_pulse_make(true, (uint32_t)TIMING.te_short * 3);
  return true;
}

static esp_err_t prepare(void *context, subghz_fields_t *fields) {
  return subghz_frame_prepare(context, fields, TIMING.frame_bits, build_waveform);
}

static void feed(void *context, bool level, uint32_t duration) {
  subghz_honeywell_wdb_rx_t *instance = context;
  switch (instance->state.rx.parser_step) {
    case HONEYWELL_WDB_RESET:
      if ((!level) && (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta)) {
        // Found header Honeywell_WDB
        instance->state.rx.decode_count_bit = 0;
        instance->state.rx.decode_data = 0;
        instance->state.rx.parser_step = HONEYWELL_WDB_SAVE_DURATION;
      }
      break;
    case HONEYWELL_WDB_SAVE_DURATION:
      if (level) { // save interval
        if (DURATION_DIFF(duration, TIMING.te_short * 3) < TIMING.te_delta) {
          if ((instance->state.rx.decode_count_bit == TIMING.frame_bits) &&
              ((instance->state.rx.decode_data & 0x01) ==
               subghz_bits_get_parity(instance->state.rx.decode_data >> 1,
                                      TIMING.frame_bits - 1))) {
            instance->state.frame.data = instance->state.rx.decode_data;
            instance->state.frame.data_count_bit = instance->state.rx.decode_count_bit;

            subghz_codec_emit(&instance->state);
          }
          instance->state.rx.parser_step = HONEYWELL_WDB_RESET;
          break;
        }
        instance->state.rx.te_last = duration;
        instance->state.rx.parser_step = HONEYWELL_WDB_CHECK_DURATION;
      } else {
        instance->state.rx.parser_step = HONEYWELL_WDB_RESET;
      }
      break;
    case HONEYWELL_WDB_CHECK_DURATION:
      if (!level) {
        if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_short) < TIMING.te_delta) &&
            (DURATION_DIFF(duration, TIMING.te_long) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 0);
          instance->state.rx.parser_step = HONEYWELL_WDB_SAVE_DURATION;
        } else if ((DURATION_DIFF(instance->state.rx.te_last, TIMING.te_long) < TIMING.te_delta) &&
                   (DURATION_DIFF(duration, TIMING.te_short) < TIMING.te_delta)) {
          subghz_bits_add_bit(&instance->state.rx, 1);
          instance->state.rx.parser_step = HONEYWELL_WDB_SAVE_DURATION;
        } else
          instance->state.rx.parser_step = HONEYWELL_WDB_RESET;
      } else {
        instance->state.rx.parser_step = HONEYWELL_WDB_RESET;
      }
      break;
  }
}

static void check_remote_controller(subghz_honeywell_wdb_rx_t *instance) {
  /*
   *
   * Frame bits used in Honeywell RCWL300A, RCWL330A, Series 3, 5, 9 and all Decor Series Wireless
   * Chimes 0000 0000 1111 1111 2222 2222 3333 3333 4444 4444 5555 5555 7654 3210 7654 3210 7654
   * 3210 7654 3210 7654 3210 7654 3210
   * XXXX XXXX XXXX XXXX XXXX XXXX XXXX XXXX XXXX XX.. XXX. .... KEY DATA (any change and receiver
   * doesn't seem to recognize signal)
   * XXXX XXXX XXXX XXXX XXXX .... .... .... .... .... .... .... KEY ID (different for each
   * transmitter)
   * .... .... .... .... .... 0000 00.. 0000 0000 00.. 000. .... KEY UNKNOWN 0 (always 0 in devices
   * I've tested)
   * .... .... .... .... .... .... ..XX .... .... .... .... .... DEVICE TYPE (10 = doorbell, 01 =
   * PIR Motion sensor)
   * .... .... .... .... .... .... .... .... .... ..XX ...X XXX. FLAG DATA (may be modified for
   * possible effects on receiver)
   * .... .... .... .... .... .... .... .... .... ..XX .... .... ALERT (00 = normal, 01 or 10 =
   * right-left halo light pattern, 11 = full volume alarm)
   * .... .... .... .... .... .... .... .... .... .... ...X .... SECRET KNOCK (0 = default, 1 if
   * doorbell is pressed 3x rapidly)
   * .... .... .... .... .... .... .... .... .... .... .... X... RELAY (1 if signal is a
   * retransmission of a received transmission, only some models)
   * .... .... .... .... .... .... .... .... .... .... .... .X.. FLAG UNKNOWN (0 = default, but 1 is
   * accepted and I don't observe any effects)
   * .... .... .... .... .... .... .... .... .... .... .... ..X. LOWBAT (1 if battery is low,
   * receiver gives low battery alert)
   * .... .... .... .... .... .... .... .... .... .... .... ...X PARITY (LSB of count of set bits in
   * previous 47 bits)
   *
   */

  instance->state.frame.serial = (instance->state.frame.data >> 28) & 0xFFFFF;
  switch ((instance->state.frame.data >> 20) & 0x3) {
    case 0x02:
      instance->device_type = "Doorbell";
      break;
    case 0x01:
      instance->device_type = "PIR-Motion";
      break;
    default:
      instance->device_type = "Unknown";
      break;
  }

  switch ((instance->state.frame.data >> 16) & 0x3) {
    case 0x00:
      instance->alert = "Normal";
      break;
    case 0x01:
    case 0x02:
      instance->alert = "High";
      break;
    case 0x03:
      instance->alert = "Full";
      break;
    default:
      instance->alert = "Unknown";
      break;
  }

  instance->secret_knock = (uint8_t)((instance->state.frame.data >> 4) & 0x1);
  instance->relay = (uint8_t)((instance->state.frame.data >> 3) & 0x1);
  instance->lowbat = (uint8_t)((instance->state.frame.data >> 1) & 0x1);
}

static esp_err_t load(void *context, subghz_fields_t *fields) {
  subghz_honeywell_wdb_rx_t *instance = context;
  return subghz_frame_read_bits(&instance->state.frame, fields, TIMING.frame_bits);
}

static void describe(void *context, subghz_text_t *output) {
  subghz_honeywell_wdb_rx_t *instance = context;
  check_remote_controller(instance);

  subghz_text_cat_printf(output,
                         "%s %dbit\r\n"
                         "Key:0x%lX%08lX\r\n"
                         "Sn:0x%05lX\r\n"
                         "DT:%s  Al:%s\r\n"
                         "SK:%01X R:%01X LBat:%01X\r\n",
                         instance->state.frame.protocol_name,
                         instance->state.frame.data_count_bit,
                         (uint32_t)((instance->state.frame.data >> 32) & 0xFFFFFFFF),
                         (uint32_t)(instance->state.frame.data & 0xFFFFFFFF),
                         instance->state.frame.serial,
                         instance->device_type,
                         instance->alert,
                         instance->secret_knock,
                         instance->relay,
                         instance->lowbat);
}

const subghz_codec_ops_t g_subghz_honeywell_wdb = {
    .decoder_size = sizeof(subghz_honeywell_wdb_rx_t),
    .encoder_size = sizeof(subghz_codec_state_t),
    .capacity = 128,
    .repeat = 3,
    .feed = feed,
    .save = subghz_frame_save,
    .load = load,
    .describe = describe,
    .prepare = prepare,
};
