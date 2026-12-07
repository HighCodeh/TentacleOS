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

#ifndef OTA_ONLINE_H
#define OTA_ONLINE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
#define OTA_ONLINE_URL_SIZE     224
#define OTA_ONLINE_MESSAGE_SIZE 112
typedef enum {
  OTA_ONLINE_IDLE,
  OTA_ONLINE_CHECKING,
  OTA_ONLINE_AVAILABLE,
  OTA_ONLINE_DOWNLOADING,
  OTA_ONLINE_READY,
  OTA_ONLINE_INSTALLING_C5,
  OTA_ONLINE_WAITING_C5,
  OTA_ONLINE_INSTALLING_P4,
  OTA_ONLINE_FAILED,
  OTA_ONLINE_CANCELLED,
  OTA_ONLINE_BACKING_UP,
  OTA_ONLINE_MIGRATING,
  OTA_ONLINE_CURRENT,
  OTA_ONLINE_NEWER_INSTALLED,
  OTA_ONLINE_STATE_COUNT
} ota_online_state_t;
typedef enum {
  OTA_ONLINE_CHECK,
  OTA_ONLINE_DOWNLOAD,
  OTA_ONLINE_INSTALL,
  OTA_ONLINE_LOCAL,
  OTA_ONLINE_ACTION_COUNT
} ota_online_action_t;
typedef struct {
  ota_online_state_t state;
  bool is_busy;
  bool is_local_http;
  bool is_migration;
  uint8_t percent;
  uint32_t received;
  uint32_t total;
  char version[32];
  char message[OTA_ONLINE_MESSAGE_SIZE];
} ota_online_snapshot_t;
void ota_online_get(ota_online_snapshot_t *out);
esp_err_t ota_online_start(ota_online_action_t action, const char *server, bool ethernet);
void ota_online_cancel(void);
void ota_online_load_server(char *out, size_t capacity);
/** Accept host[:port]; infer HTTP for LAN hosts and HTTPS otherwise. Explicit URLs remain valid. */
esp_err_t ota_online_normalize_server(const char *input, char *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
