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

#ifndef SKIMMER_DETECTOR_H
#define SKIMMER_DETECTOR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "host/ble_hs.h"

#define SKIMMER_DETECTOR_MAX_RESULTS 50

/**
 * @brief Record for a detected potential BLE skimmer device.
 */
typedef struct {
  ble_addr_t addr;
  int8_t rssi;
  char name[32];
  uint32_t last_seen;
  char detection_reason[32];
} skimmer_detector_record_t;

/**
 * @brief Start scanning for potential BLE skimmer devices.
 *
 * @return true if started, false on failure.
 */
bool skimmer_detector_start(void);

/**
 * @brief Stop the skimmer detection scan.
 */
void skimmer_detector_stop(void);

/**
 * @brief Get the list of detected potential skimmers.
 *
 * @param[out] out_count Pointer to store the number of results.
 * @return Pointer to the results array, or NULL if empty.
 */
skimmer_detector_record_t *skimmer_detector_get_results(uint16_t *out_count);

/**
 * @brief Clear all detected skimmer results.
 */
void skimmer_detector_clear_results(void);

/** Copy a consistent result list; no pointer into the scanner's storage escapes. */
esp_err_t skimmer_detector_snapshot(skimmer_detector_record_t *out_records,
                                    uint16_t capacity,
                                    uint16_t *out_count,
                                    bool *out_is_running);

#ifdef __cplusplus
}
#endif

#endif // SKIMMER_DETECTOR_H
