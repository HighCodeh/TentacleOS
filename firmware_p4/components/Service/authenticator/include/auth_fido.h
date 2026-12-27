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

#ifndef AUTH_FIDO_H
#define AUTH_FIDO_H

#include "auth_vault.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_FIDO_MESSAGE_MAX 4096U

typedef struct auth_fido auth_fido_t;
typedef enum {
  AUTH_FIDO_CANCEL,
  AUTH_FIDO_TIMEOUT,
  AUTH_FIDO_DENY,
  AUTH_FIDO_ALLOW
} auth_fido_presence_t;
typedef auth_fido_presence_t (*auth_fido_presence_cb_t)(void *context);
typedef void (*auth_fido_keepalive_cb_t)(void *context, uint8_t status);
typedef uint32_t (*auth_fido_time_cb_t)(void *context);
typedef struct {
  void *context;
  auth_fido_presence_cb_t presence;
  auth_fido_keepalive_cb_t keepalive;
  auth_fido_time_cb_t now;
} auth_fido_hooks_t;

// One serialized worker owns the context and its vault until close.
esp_err_t
auth_fido_open(auth_vault_t *vault, const auth_fido_hooks_t *hooks, auth_fido_t **out_fido);
void auth_fido_close(auth_fido_t *fido);
esp_err_t auth_fido_request(auth_fido_t *fido,
                            const uint8_t *request,
                            size_t request_size,
                            uint8_t *out_response,
                            size_t capacity,
                            size_t *out_size);

#ifdef __cplusplus
}
#endif
#endif
