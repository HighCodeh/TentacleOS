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

#ifndef NFC_PROFILE_CATALOG_H
#define NFC_PROFILE_CATALOG_H

#include "nfc_profile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  bool is_running;
  esp_err_t error;
} nfc_profile_catalog_status_t;

/* One owner at a time; each successful request replaces its previous page. */
esp_err_t nfc_profile_catalog_start(const void *owner,
                                    const nfc_profile_query_t *query,
                                    uint32_t *out_ticket);
esp_err_t nfc_profile_catalog_get(const void *owner,
                                  uint32_t ticket,
                                  nfc_profile_catalog_status_t *out_status,
                                  nfc_profile_page_t *out_page);
/* Nonblocking cancellation. Retry until ESP_OK before considering resources released. */
esp_err_t nfc_profile_catalog_release(const void *owner);
bool nfc_profile_catalog_is_active(void);

#ifdef __cplusplus
}
#endif
#endif
