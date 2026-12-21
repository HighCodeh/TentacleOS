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

#ifndef AUTH_VAULT_H
#define AUTH_VAULT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#include "auth_crypto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_VAULT_RECORD_COUNT         96U
#define AUTH_VAULT_DATA_MAX             1024U
#define AUTH_VAULT_PASSWORD_MIN         8U
#define AUTH_VAULT_PASSWORD_MAX         128U
#define AUTH_VAULT_BACKUP_NAME_MAX      48U
#define AUTH_VAULT_KIND_OTP             256U
#define AUTH_VAULT_KIND_FIDO_PIN        1U
#define AUTH_VAULT_KIND_FIDO_CREDENTIAL 2U
#define AUTH_VAULT_KIND_FIDO_COUNTER    3U
#ifndef AUTH_VAULT_DIRECTORY
#define AUTH_VAULT_DIRECTORY "/sdcard/authentication"
#endif
#define AUTH_VAULT_BACKUP_DIRECTORY AUTH_VAULT_DIRECTORY ".backups"

typedef struct auth_vault auth_vault_t;

typedef struct {
  uint32_t id;
  uint32_t kind;
  size_t size;
  const uint8_t *data;
} auth_vault_item_t;

esp_err_t auth_vault_open(const char *password, bool is_create, auth_vault_t **out_vault);
// Reports file presence only; opening with the password validates the contents.
esp_err_t auth_vault_probe(bool *out_present);
esp_err_t auth_vault_open_with_progress(const char *password,
                                        bool is_create,
                                        const auth_crypto_progress_t *progress,
                                        auth_vault_t **out_vault);
void auth_vault_close(auth_vault_t *vault);
esp_err_t auth_vault_find(auth_vault_t *vault, auth_vault_item_t *item);
esp_err_t auth_vault_write(auth_vault_t *vault, auth_vault_item_t *item);
esp_err_t auth_vault_delete(auth_vault_t *vault, uint32_t id);
esp_err_t auth_vault_clear_fido(auth_vault_t *vault);
esp_err_t auth_vault_change_password(auth_vault_t *vault,
                                     const char *password,
                                     const auth_crypto_progress_t *progress);
esp_err_t auth_vault_backup(auth_vault_t *vault, const char *name);
esp_err_t auth_vault_erase(auth_vault_t *vault);
size_t auth_vault_remaining(const auth_vault_t *vault);

#ifdef __cplusplus
}
#endif
#endif
