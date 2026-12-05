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

#ifndef CC1101_AUDIO_H
#define CC1101_AUDIO_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#define CC1101_AUDIO_PACKET_SIZE 60U
/* Caller owns CC1101 lease; restore with cc1101_bench_restore before release. */
esp_err_t cc1101_audio_prepare(uint32_t frequency);
esp_err_t cc1101_audio_prepare_live(uint32_t frequency);
esp_err_t cc1101_audio_receive(uint8_t *packet, bool *present, bool *crc_ok, int16_t *rssi);
esp_err_t cc1101_audio_receive_live(uint8_t *packet, bool *present, bool *crc_ok, int16_t *rssi);
#endif
