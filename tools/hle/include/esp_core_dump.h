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

#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t mcause;
    uint32_t mtval;
    uint32_t ra;
    uint32_t sp;
} esp_core_dump_summary_extra_info_t;

typedef struct {
    uint32_t exc_tcb;
    char exc_task[16];
    uint32_t exc_pc;
    esp_core_dump_summary_extra_info_t ex_info;
} esp_core_dump_summary_t;

static inline esp_err_t esp_core_dump_image_check(void) { return ESP_ERR_NOT_FOUND; }
static inline esp_err_t esp_core_dump_image_erase(void) { return ESP_OK; }
static inline esp_err_t esp_core_dump_get_summary(esp_core_dump_summary_t *summary) {
    (void)summary;
    return ESP_ERR_NOT_FOUND;
}

#ifdef __cplusplus
}
#endif
