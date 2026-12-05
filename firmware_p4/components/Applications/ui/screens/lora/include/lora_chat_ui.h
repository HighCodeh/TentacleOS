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

#ifndef LORA_CHAT_UI_H
#define LORA_CHAT_UI_H

#include "lora_session.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Open the LoRa chat screen — peer-to-peer text messaging between
 *        HighBoy units over the SX1262 radio. OK composes a message, BACK
 *        exits, UP/DOWN scroll the conversation.
 */
void ui_lora_chat_open(void);
/** Stop UI timers; the mesh session keeps running outside this screen. */
void ui_lora_chat_close(void);

/**
 * @brief Open the LoRa screen directly on the chat conversation view (linked),
 *        skipping the protocol picker. Used as the boot landing screen.
 */
void ui_lora_chat_open_chat(void);

/** LVGL thread only: visible conversation at its newest messages, or NONE. */
lora_proto_t ui_lora_chat_reading_protocol(void);
/** Update the home unread label without navigating or rebuilding the view. */
void ui_lora_chat_refresh_unread(void);

#ifdef __cplusplus
}
#endif

#endif // LORA_CHAT_UI_H
