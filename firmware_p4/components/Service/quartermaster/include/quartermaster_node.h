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

#ifndef QUARTERMASTER_NODE_H
#define QUARTERMASTER_NODE_H
#include "quartermaster_service.h"
#include "qm_node.h"
esp_err_t quartermaster_node_control(quartermaster_owner_t owner, unsigned action, unsigned value);
void quartermaster_node_snapshot(qm_node_view_t *out);
void quartermaster_node_cancel(quartermaster_owner_t owner);
void quartermaster_node_keepalive(void);
#endif
