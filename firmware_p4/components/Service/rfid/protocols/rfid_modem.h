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

#ifndef RFID_MODEM_H
#define RFID_MODEM_H
#include <stdbool.h>
#include <stdint.h>

typedef enum {
  RFID_MANCHESTER_SHORT_LOW = 0,
  RFID_MANCHESTER_SHORT_HIGH = 2,
  RFID_MANCHESTER_LONG_LOW = 4,
  RFID_MANCHESTER_LONG_HIGH = 6,
  RFID_MANCHESTER_RESET = 8
} rfid_manchester_event_t;
typedef enum {
  RFID_MANCHESTER_START_ONE,
  RFID_MANCHESTER_MID_ONE,
  RFID_MANCHESTER_MID_ZERO,
  RFID_MANCHESTER_START_ZERO
} rfid_manchester_state_t;
typedef struct {
  uint32_t low_us, low_count, high_us, high_count;
} rfid_fsk_config_t;
typedef struct {
  rfid_fsk_config_t config;
  uint32_t midpoint_us, first_half_us, count;
  bool inverted, last_high;
} rfid_fsk_demod_t;
typedef struct {
  bool value;
  uint32_t count;
} rfid_fsk_result_t;
typedef struct {
  uint16_t periods[2], bit_cycles;
  int32_t phase;
  uint32_t second_half;
} rfid_fsk_osc_t;

bool rfid_manchester_advance(rfid_manchester_state_t state,
                             rfid_manchester_event_t event,
                             rfid_manchester_state_t *out_state,
                             bool *out_bit);
void rfid_fsk_initialize(rfid_fsk_demod_t *state, rfid_fsk_config_t config);
void rfid_fsk_feed(rfid_fsk_demod_t *state,
                   bool level,
                   uint32_t duration_us,
                   rfid_fsk_result_t *out_result);
void rfid_fsk_osc_initialize(rfid_fsk_osc_t *state, uint16_t low, uint16_t high, uint16_t cycles);
void rfid_fsk_osc_reset(rfid_fsk_osc_t *state);
bool rfid_fsk_osc_next(rfid_fsk_osc_t *state, bool bit, uint32_t *out_period);
bool rfid_fsk_osc_next_half(rfid_fsk_osc_t *state,
                            bool bit,
                            bool *out_level,
                            uint32_t *out_duration);
#endif
