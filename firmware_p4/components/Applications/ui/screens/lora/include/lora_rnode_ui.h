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

#ifndef LORA_RNODE_UI_H
#define LORA_RNODE_UI_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Open the real receive-only SX1262 engineering screen.
 *        parameters (Freq / SF / BW
 * / CR / TX power) plus live RX/TX frame counters and the last received RSSI/SNR, all ticking as
 * mock traffic arrives. BACK or LEFT returns to the LoRa chat hub.
 */
void ui_lora_rnode_open(void);
void ui_lora_rnode_close(void);

#ifdef __cplusplus
}
#endif

#endif // LORA_RNODE_UI_H
