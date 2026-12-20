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

#ifndef AUTH_ACCOUNTS_H
#define AUTH_ACCOUNTS_H

#include "auth_otp.h"
#include "auth_vault.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t id;
  char label[AUTH_OTP_LABEL_MAX + 1];
  char issuer[AUTH_OTP_LABEL_MAX + 1];
  uint8_t type;
  uint8_t digits;
  uint32_t period;
} auth_accounts_entry_t;

esp_err_t auth_accounts_add(auth_vault_t *vault, const char *uri, uint32_t *out_id);
esp_err_t auth_accounts_next(auth_vault_t *vault, uint32_t after, auth_accounts_entry_t *out_entry);
/** Find the preceding OTP entry; before=0 selects the last entry. */
esp_err_t
auth_accounts_previous(auth_vault_t *vault, uint32_t before, auth_accounts_entry_t *out_entry);
esp_err_t auth_accounts_code(auth_vault_t *vault,
                             uint32_t id,
                             uint64_t utc_seconds,
                             bool is_time_synced,
                             bool is_advance_hotp,
                             char out_code[AUTH_OTP_CODE_SIZE],
                             uint32_t *out_remaining);
esp_err_t auth_accounts_delete(auth_vault_t *vault, uint32_t id);

#ifdef __cplusplus
}
#endif
#endif
