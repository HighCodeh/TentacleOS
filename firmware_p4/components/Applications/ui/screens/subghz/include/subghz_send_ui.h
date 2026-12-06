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

#ifndef UI_SUBGHZ_SEND_H
#define UI_SUBGHZ_SEND_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Open the Sub-GHz "Send" screen: pick a saved capture from the SD library
 *        and replay it over the CC1101 transmitter.
 */
/* Select a file before navigating to SCREEN_SUBGHZ_SEND; does not transmit. */
esp_err_t ui_subghz_send_capture(uint32_t sequence);
void ui_subghz_send_return_to_continuous(void);
void ui_subghz_send_select(const char *name);
void ui_subghz_send_open(void);
void ui_subghz_send_stop(void);

#ifdef __cplusplus
}
#endif

#endif // UI_SUBGHZ_SEND_H
