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

#ifndef OTA_AUDIT_H
#define OTA_AUDIT_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_AUDIT_PATH "/sdcard/update/ota-history.jsonl"

/** Task context only. Best effort; never determines firmware validity. */
esp_err_t ota_audit_record(
    const char *source, const char *chip, const char *event, esp_err_t result, const char *detail);
/** Record actual running/selected slots and retained rollback state after SD mounts. */
void ota_audit_boot(void);

#ifdef __cplusplus
}
#endif
#endif
