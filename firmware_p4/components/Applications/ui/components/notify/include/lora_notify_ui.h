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

#ifndef LORA_NOTIFY_UI_H
#define LORA_NOTIFY_UI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lora_session.h"

/** Global UI lifetime; all calls require the LVGL lock. Never starts a radio. */
esp_err_t lora_notify_ui_init(void);
bool lora_notify_ui_enabled(void);
/** Checked persistence; enabling starts at the current message tail. */
esp_err_t lora_notify_ui_set_enabled(bool enabled);
uint16_t lora_notify_ui_unread(lora_proto_t proto);

#ifdef __cplusplus
}
#endif
#endif
