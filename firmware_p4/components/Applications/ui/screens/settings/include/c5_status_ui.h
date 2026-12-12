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

#ifndef C5_STATUS_UI_H
#define C5_STATUS_UI_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  C5_STATUS_ACTION_SYNC = 0,
  C5_STATUS_ACTION_REBOOT,
  C5_STATUS_ACTION_DOWNLOAD,
  C5_STATUS_ACTION_COUNT
} c5_status_action_t;

esp_err_t ui_c5_status_run_maintenance(c5_status_action_t action);

/** @brief Open the C5 co-processor status screen with link information and maintenance actions. */
void ui_c5_status_open(void);
void ui_c5_status_close(void);

#ifdef __cplusplus
}
#endif

#endif // C5_STATUS_UI_H
