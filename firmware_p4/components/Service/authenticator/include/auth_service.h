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

#ifndef AUTH_SERVICE_H
#define AUTH_SERVICE_H

#include "auth_accounts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_SERVICE_RP_MAX   253U
#define AUTH_SERVICE_TEXT_MAX AUTH_OTP_URI_MAX

typedef enum {
  AUTH_SERVICE_LOCKED,
  AUTH_SERVICE_OPENING,
  AUTH_SERVICE_READY,
  AUTH_SERVICE_CLOSING,
  AUTH_SERVICE_PHASE_COUNT
} auth_service_phase_t;
typedef enum {
  AUTH_SERVICE_NEXT = 1,
  AUTH_SERVICE_ADD,
  AUTH_SERVICE_CODE,
  AUTH_SERVICE_HOTP,
  AUTH_SERVICE_DELETE,
  AUTH_SERVICE_PASSKEY_START,
  AUTH_SERVICE_PASSKEY_STOP,
  AUTH_SERVICE_PREVIOUS,
  AUTH_SERVICE_PASSWORD,
  AUTH_SERVICE_BACKUP,
  AUTH_SERVICE_ERASE,
  AUTH_SERVICE_OP_COUNT
} auth_service_op_t;
typedef enum {
  AUTH_SERVICE_NATIVE,
  AUTH_SERVICE_COMPANION,
  AUTH_SERVICE_CONSOLE,
  AUTH_SERVICE_OWNER_COUNT
} auth_service_owner_t;
typedef struct {
  uint32_t ticket;
  uint32_t revision;
  uint32_t presence_ticket;
  uint32_t remaining_seconds;
  uint32_t stack_min_bytes;
  esp_err_t error;
  uint8_t phase;
  uint8_t operation;
  uint8_t owner;
  bool is_busy;
  bool is_passkey;
  bool is_connected;
  bool is_presence;
  bool is_reset;
  bool is_time_synced;
  auth_accounts_entry_t entry;
  char code[AUTH_OTP_CODE_SIZE];
  char relying_party[AUTH_SERVICE_RP_MAX + 1];
} auth_service_snapshot_t;

esp_err_t auth_service_open(auth_service_owner_t owner,
                            const char *password,
                            bool is_create,
                            uint32_t *out_ticket);
esp_err_t
auth_service_submit(uint32_t ticket, auth_service_op_t operation, uint32_t id, const char *text);
esp_err_t auth_service_snapshot(uint32_t ticket, auth_service_snapshot_t *out_snapshot);
// Passive observers do not extend the controlling client lease.
esp_err_t auth_service_peek(uint32_t ticket, auth_service_snapshot_t *out_snapshot);
uint32_t auth_service_ticket(void);
esp_err_t auth_service_close(uint32_t ticket);
void auth_service_disconnect(void);
// Native input only. Never export this function through Host Link or scripts.
esp_err_t auth_service_confirm(uint32_t ticket, uint32_t presence_ticket, bool is_allow);

#ifdef __cplusplus
}
#endif
#endif
