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

#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_pins_init(void);
// Idle-only deep sleep: BACK wakes P4; retained intent triggers a C5 reset pulse on boot.
esp_err_t board_pins_prepare_sleep(void);
esp_err_t board_pins_prepare_light_sleep(void);
esp_err_t board_pins_hold_c5_controls(void);
void board_pins_note_c5_sleep(bool may_sleep);
esp_err_t board_pins_wake_c5(void);
esp_err_t board_pins_cancel_sleep(void);
// Arms ROM download for the next restart; caller must immediately call esp_restart().
esp_err_t board_pins_prepare_download_p4(void);
// Caller must exclusively own an idle bridge. Normal boot only; never asserts BOOT.
esp_err_t board_pins_reset_c5(void);
// Caller must exclusively own an idle bridge. Holds BOOT asserted until P4 restart.
esp_err_t board_pins_download_c5(void);

#ifdef __cplusplus
}
#endif

#endif
