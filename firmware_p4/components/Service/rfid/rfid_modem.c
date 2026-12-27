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

#include "protocols/rfid_modem.h"

#include <stddef.h>
#include <string.h>

#include "esp_log.h"

#define MANCHESTER_STATE_MASK 3U
#define FSK_PULSE_LIMIT       4096U

static const char *TAG = "RFID_MODEM";

bool rfid_manchester_advance(rfid_manchester_state_t state,
                             rfid_manchester_event_t event,
                             rfid_manchester_state_t *out_state,
                             bool *out_bit) {
  static const uint8_t TRANSITIONS[] = {0x01, 0x91, 0x9B, 0xFB};
  *out_state = RFID_MANCHESTER_MID_ONE;
  if (event == RFID_MANCHESTER_RESET || (unsigned)state >= sizeof(TRANSITIONS) ||
      (unsigned)event > RFID_MANCHESTER_LONG_HIGH || ((unsigned)event & 1U) != 0) {
    return false;
  }
  rfid_manchester_state_t next = (TRANSITIONS[state] >> event) & MANCHESTER_STATE_MASK;
  if (next == state) {
    return false;
  }
  *out_state = next;
  if (next == RFID_MANCHESTER_MID_ONE || next == RFID_MANCHESTER_MID_ZERO) {
    if (out_bit != NULL)
      *out_bit = next == RFID_MANCHESTER_MID_ONE;
    return true;
  }
  return false;
}
void rfid_fsk_initialize(rfid_fsk_demod_t *state, rfid_fsk_config_t config) {
  memset(state, 0, sizeof(*state));
  if (config.low_us > config.high_us) {
    uint32_t time = config.low_us, count = config.low_count;
    config.low_us = config.high_us;
    config.low_count = config.high_count;
    config.high_us = time;
    config.high_count = count;
    state->inverted = true;
  }
  state->config = config;
  state->midpoint_us = config.low_us + (config.high_us - config.low_us) / 2U;
}
void rfid_fsk_feed(rfid_fsk_demod_t *state,
                   bool level,
                   uint32_t duration_us,
                   rfid_fsk_result_t *out_result) {
  *out_result = (rfid_fsk_result_t){0};
  if (level) {
    state->first_half_us = duration_us;
    return;
  }
  uint64_t period = (uint64_t)state->first_half_us + duration_us;
  state->first_half_us = 0;
  if (period < state->config.low_us || period >= state->config.high_us ||
      state->config.low_count == 0 || state->config.high_count == 0) {
    state->count = 0;
    return;
  }
  if (state->count >= FSK_PULSE_LIMIT) {
    state->count = 0;
    ESP_LOGD(TAG, "Discarding unbounded FSK run");
    return;
  }
  state->count++;
  bool is_high = period >= state->midpoint_us;
  if (state->last_high != is_high) {
    out_result->count = (state->count + 1U) /
                        (state->last_high ? state->config.high_count : state->config.low_count);
    out_result->value = state->last_high != state->inverted;
    state->count = 0;
    state->last_high = is_high;
  }
}
void rfid_fsk_osc_initialize(rfid_fsk_osc_t *state, uint16_t low, uint16_t high, uint16_t cycles) {
  *state = (rfid_fsk_osc_t){.periods = {low, high}, .bit_cycles = cycles};
}
void rfid_fsk_osc_reset(rfid_fsk_osc_t *state) {
  state->phase = 0;
  state->second_half = 0;
}
bool rfid_fsk_osc_next(rfid_fsk_osc_t *state, bool bit, uint32_t *out_period) {
  *out_period = state->periods[bit];
  state->phase += *out_period;
  if (state->phase > state->bit_cycles) {
    state->phase -= state->bit_cycles;
    return true;
  }
  return false;
}
bool rfid_fsk_osc_next_half(rfid_fsk_osc_t *state,
                            bool bit,
                            bool *out_level,
                            uint32_t *out_duration) {
  if (state->second_half != 0) {
    *out_duration = state->second_half;
    *out_level = false;
    state->second_half = 0;
    return false;
  }
  uint32_t period = 0;
  bool is_next = rfid_fsk_osc_next(state, bit, &period);
  *out_duration = period / 2U;
  *out_level = true;
  state->second_half = period - *out_duration;
  return is_next;
}
