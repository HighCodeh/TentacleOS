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

#ifndef LORA_NODES_UI_H
#define LORA_NODES_UI_H

#include "lvgl.h"
#include "input_manager.h"
#include "lora_session.h"

#ifdef __cplusplus
extern "C" {
#endif

void lora_nodes_ui_create(lv_obj_t *parent, lora_proto_t protocol);
void lora_nodes_ui_close(void);
/** False only for BACK from the list (caller returns to the mesh home). */
bool lora_nodes_ui_input(const input_event_t *event);

#ifdef __cplusplus
}
#endif
#endif
