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

#ifndef QUARTERMASTER_SERVICE_H
#define QUARTERMASTER_SERVICE_H
#include "esp_err.h"
#include "qm_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
  QUARTERMASTER_OWNER_NATIVE = 0,
  QUARTERMASTER_OWNER_COMPANION = 1,
  QUARTERMASTER_OWNER_NONE = 2,
  QUARTERMASTER_OWNER_CONSOLE = 3
} quartermaster_owner_t;
static inline bool quartermaster_owner_valid(quartermaster_owner_t owner) {
  return owner == QUARTERMASTER_OWNER_NATIVE || owner == QUARTERMASTER_OWNER_COMPANION ||
         owner == QUARTERMASTER_OWNER_CONSOLE;
}
typedef enum {
  QUARTERMASTER_STOP,
  QUARTERMASTER_PAUSE,
  QUARTERMASTER_QUIET,
  QUARTERMASTER_BAUD,
  QUARTERMASTER_PAUSE_ON,
  QUARTERMASTER_PAUSE_OFF,
  QUARTERMASTER_QUIET_ON,
  QUARTERMASTER_QUIET_OFF,
  QUARTERMASTER_CONTROL_COUNT
} quartermaster_control_t;
bool quartermaster_service_radio_event(const qm_radio_event_t *event);
bool quartermaster_storage_acquire(void);
void quartermaster_storage_release(void);
esp_err_t quartermaster_service_start(quartermaster_owner_t owner);
esp_err_t quartermaster_service_control(quartermaster_owner_t owner,
                                        quartermaster_control_t control);
void quartermaster_service_snapshot(qm_snapshot_t *out);
bool quartermaster_service_active(void);
quartermaster_owner_t quartermaster_service_owner(void);
void quartermaster_service_disconnect(void);
void quartermaster_service_keepalive(void);
#ifdef __cplusplus
}
#endif
#endif
