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

#ifndef COMPANION_SESSION_H
#define COMPANION_SESSION_H

#include <stdbool.h>
#include "esp_err.h"
#include "spi_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  COMPANION_TRANSPORT_BLE = 0,
  COMPANION_TRANSPORT_WEB,
  COMPANION_TRANSPORT_COUNT
} companion_transport_t;

typedef enum {
  COMPANION_SESSION_IDLE = 0,
  COMPANION_SESSION_STARTING,
  COMPANION_SESSION_WAITING,
  COMPANION_SESSION_CONNECTED,
  COMPANION_SESSION_STOPPING,
  COMPANION_SESSION_ERROR,
  COMPANION_SESSION_COUNT
} companion_session_state_t;

typedef enum {
  COMPANION_C5_ACTION_NONE = 0,
  COMPANION_C5_ACTION_SYNC,
  COMPANION_C5_ACTION_REBOOT,
  COMPANION_C5_ACTION_DOWNLOAD,
  COMPANION_C5_ACTION_CONSOLE,
  COMPANION_C5_ACTION_UPDATE,
  COMPANION_C5_ACTION_COUNT
} companion_c5_action_t;

typedef struct {
  companion_transport_t transport;
  companion_session_state_t state;
  bool is_exclusive;
  esp_err_t error;
  char address[SPI_HOST_WEB_IP_LEN];
} companion_session_snapshot_t;

esp_err_t companion_session_start(companion_transport_t transport);
void companion_session_stop(void);
/* UI consumes only after transport, remote tools and power leases retire. */
bool companion_session_take_deep_sleep_request(void);
bool companion_session_take_power_off_request(void);
companion_c5_action_t companion_session_take_c5_request(void);
uint8_t companion_session_restart_handle(uint16_t command,
                                         const uint8_t *payload,
                                         uint16_t length,
                                         uint8_t *out,
                                         uint16_t capacity,
                                         uint16_t *out_length);
void companion_session_get(companion_session_snapshot_t *out_snapshot);
bool companion_session_is_exclusive(void);

#ifdef __cplusplus
}
#endif
#endif
