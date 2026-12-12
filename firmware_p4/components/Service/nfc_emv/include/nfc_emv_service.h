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

#ifndef NFC_EMV_SERVICE_H
#define NFC_EMV_SERVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emv.h"
#include "nfc_emv.h"
#include "iso_dep.h"
#include "poller.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NFC_EMV_SERVICE_MAX_APPS 8U

typedef enum {
  NFC_EMV_STAGE_IDLE,
  NFC_EMV_STAGE_INIT,
  NFC_EMV_STAGE_SEARCH,
  NFC_EMV_STAGE_ACTIVATE,
  NFC_EMV_STAGE_PPSE,
  NFC_EMV_STAGE_SELECT,
  NFC_EMV_STAGE_DONE,
  NFC_EMV_STAGE_COUNT,
} nfc_emv_service_stage_t;

typedef struct {
  hb_nfc_err_t err;
  nfc_emv_service_stage_t failed_stage;
  nfc_iso14443a_data_t card;
  nfc_iso_dep_data_t dep;
  emv_app_t apps[NFC_EMV_SERVICE_MAX_APPS];
  uint16_t app_sw[NFC_EMV_SERVICE_MAX_APPS];
  esp_err_t app_error[NFC_EMV_SERVICE_MAX_APPS];
  char saved[NFC_EMV_SERVICE_MAX_APPS][32];
  uint16_t ppse_sw;
  size_t app_count;
} nfc_emv_service_result_t;

typedef struct {
  bool running;
  bool cancelled;
  nfc_emv_service_stage_t stage;
  nfc_emv_service_result_t result;
} nfc_emv_service_status_t;

/* NULL filename scans; otherwise a basename directly inside nfc/dumps. */
esp_err_t nfc_emv_service_start(const void *owner, const char *filename);
esp_err_t nfc_emv_service_cancel(const void *owner);
bool nfc_emv_service_is_active(const void *owner);
esp_err_t nfc_emv_service_status(const void *owner, nfc_emv_service_status_t *out);
esp_err_t nfc_emv_service_card(const void *owner, size_t index, nfc_emv_card_t *out);

#ifdef __cplusplus
}
#endif
#endif
