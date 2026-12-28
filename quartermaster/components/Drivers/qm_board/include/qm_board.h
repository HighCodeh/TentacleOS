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

#ifndef QM_BOARD_H
#define QM_BOARD_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "qm_core.h"
esp_err_t qm_board_init(void);
esp_err_t qm_board_usb_select(bool native);
esp_err_t qm_board_display(void);
esp_err_t qm_board_storage(void);
esp_err_t qm_board_gps(uint32_t baud);
esp_err_t qm_board_exchange(qm_wire_t *request, qm_wire_t *response);
uint32_t qm_board_now(void);
int qm_board_key(void);
bool qm_board_power_ok(void);
void qm_board_tone(uint8_t category, bool (*allowed)(void));
esp_err_t qm_board_audio_prepare(void);
void qm_board_audio_stop(void);
#endif
