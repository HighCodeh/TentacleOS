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

#ifndef QM_NODE_TEST_RESOURCE_H
#define QM_NODE_TEST_RESOURCE_H
#include "qm_test_hal.h"
#define RES_OWNER_COMPANION 1
#define RES_HANDLE_NONE 0
typedef uint32_t res_handle_t;
typedef struct {int id,lane,owner_kind;void *owner_task;uint8_t priority;bool allow_preempt;void (*on_revoke)(void *);void *user;} res_request_t;
esp_err_t resource_acquire(const res_request_t *,res_handle_t *);
esp_err_t resource_release(res_handle_t);
bool resource_handle_valid(res_handle_t);
#endif
