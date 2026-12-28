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

#ifndef QM_CREDENTIALS_H
#define QM_CREDENTIALS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define QM_KEY_MAX_BYTES 256U
typedef enum {
  QM_KEY_WIGLE_NAME,
  QM_KEY_WIGLE_TOKEN,
  QM_KEY_WDGWARS,
  QM_KEY_WARDRIFT,
  QM_CREDENTIAL_COUNT
} qm_credential_t;
typedef struct {
  uint8_t present;
  bool available;
} qm_credentials_status_t;
const char *qm_credentials_label(qm_credential_t field);
bool qm_credentials_valid(qm_credential_t field, const char *value, size_t length);
unsigned qm_credentials_sites(uint8_t present);
void qm_credentials_wipe(void *buffer, size_t size);
#ifdef __cplusplus
}
#endif
#endif
