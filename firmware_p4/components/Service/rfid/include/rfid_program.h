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

#ifndef RFID_PROGRAM_H
#define RFID_PROGRAM_H

#include "rfid_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_PROGRAM_PULSE_MAX 1536U

typedef struct {
  lf_rfid_rmt_pulse_t *pulses;
  size_t capacity;
  size_t count;
} rfid_program_wave_t;

typedef struct {
  uint32_t password;
  uint8_t address;
  uint32_t data;
  bool include_login;
} rfid_em4305_command_t;

/* Builds one finite carrier envelope without touching GPIO. */
esp_err_t rfid_program_build(const rfid_program_plan_t *plan, rfid_program_wave_t *out_wave);
esp_err_t rfid_program_build_em4305_login(uint32_t password, rfid_program_wave_t *out_wave);
esp_err_t rfid_program_build_em4305_write(const rfid_em4305_command_t *command,
                                          rfid_program_wave_t *out_wave);

#ifdef __cplusplus
}
#endif
#endif
