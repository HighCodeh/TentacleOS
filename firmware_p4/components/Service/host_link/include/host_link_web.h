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

#ifndef HOST_LINK_WEB_H
#define HOST_LINK_WEB_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "spi_protocol.h"
#include "resource_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  HOST_LINK_WEB_IDLE = 0,
  HOST_LINK_WEB_STARTING,
  HOST_LINK_WEB_WAITING,
  HOST_LINK_WEB_CONNECTED,
  HOST_LINK_WEB_STOPPING,
  HOST_LINK_WEB_ERROR,
  HOST_LINK_WEB_COUNT
} host_link_web_state_t;

typedef struct {
  host_link_web_state_t state;
  esp_err_t error;
  bool is_worker_active;
  char address[SPI_HOST_WEB_IP_LEN];
} host_link_web_snapshot_t;

esp_err_t host_link_web_start(void);
void host_link_web_stop(void);
void host_link_web_get_snapshot(host_link_web_snapshot_t *out_snapshot);
bool host_link_web_is_active(void);
/** Valid only while the connected Web transport owns the Wi-Fi AP. */
res_handle_t host_link_web_get_wifi_lease(void);

#ifdef __cplusplus
}
#endif
#endif
