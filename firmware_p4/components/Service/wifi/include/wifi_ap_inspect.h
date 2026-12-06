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

#ifndef WIFI_AP_INSPECT_H
#define WIFI_AP_INSPECT_H

#include "wifi_live_scan.h"
#include "wifi_signal_tracker.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_AP_INSPECT_CLIENTS   32
#define WIFI_AP_INSPECT_PATH_SIZE 160
#define WIFI_AP_INSPECT_MAC_SIZE  6

typedef struct {
  uint8_t mac[WIFI_AP_INSPECT_MAC_SIZE];
  int8_t rssi;
  uint32_t frames;
  uint32_t last_seen_ms;
  bool has_rssi;
  /** Uplink-only RSSI samples; last_seen_ms above also includes downlink sightings. */
  wifi_live_scan_observation_t signal;
} wifi_ap_inspect_client_t;

typedef struct {
  wifi_ap_record_t ap;
  wifi_live_scan_observation_t signal;
  wifi_ap_inspect_client_t clients[WIFI_AP_INSPECT_CLIENTS];
  uint16_t client_count;
  uint32_t frames;
  bool is_busy;
  bool is_monitoring;
  bool has_signal;
  bool is_saved;
  esp_err_t error;
  char path[WIFI_AP_INSPECT_PATH_SIZE];
} wifi_ap_inspect_snapshot_t;

/** Start an asynchronous passive observer. Stop live discovery first; the worker
 * waits for its current channel to drain. Busy rejects another start/save.
 * Canonical behavior and limitations: docs/wifi/README.md, AP discovery.
 */
esp_err_t wifi_ap_inspect_start(const wifi_ap_record_t *ap);
esp_err_t wifi_ap_inspect_save(const wifi_ap_record_t *ap,
                               const wifi_live_scan_observation_t *signal);
/** Request cancellation; is_busy remains true until radio/SD cleanup finishes. */
void wifi_ap_inspect_stop(void);
bool wifi_ap_inspect_is_busy(void);
void wifi_ap_inspect_snapshot(wifi_ap_inspect_snapshot_t *out_snapshot);
/** Passive target level: AP beacons/probe responses or a client's own uplink.
 * Copies bounded samples under the service lock, then filters outside it.
 * Timestamps describe P4 delivery, not a synchronized C5 RF timestamp.
 * A stale result still exposes its last level and age; false means not fresh.
 */
bool wifi_ap_inspect_signal_read(const uint8_t mac[WIFI_AP_INSPECT_MAC_SIZE],
                                 wifi_signal_reading_t *out);

#ifdef __cplusplus
}
#endif
#endif
