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

#ifndef SUBGHZ_WORKSPACE_H
#define SUBGHZ_WORKSPACE_H

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef esp_err_t (*subghz_workspace_job_cb_t)(void *context);

// The job owns all allocations until rewind or return, including error exits.
esp_err_t subghz_workspace_run(subghz_workspace_job_cb_t job, void *context);
void *subghz_workspace_alloc(size_t size);
size_t subghz_workspace_mark(void);
size_t subghz_workspace_available(void);
void subghz_workspace_rewind(size_t mark);
void subghz_workspace_fault(void);

#ifdef __cplusplus
}
#endif

#endif
