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

#ifndef WIFI_SIGNAL_TRACKER_H
#define WIFI_SIGNAL_TRACKER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_SIGNAL_TRACKER_CAPACITY   128
#define WIFI_SIGNAL_SAMPLE_INTERVAL_MS 32
#define WIFI_SIGNAL_HISTORY_COUNT      16
#define WIFI_SIGNAL_HISTORY_BIN_MS     200
#define WIFI_SIGNAL_STALE_MS           3000
#define WIFI_SIGNAL_CUE_LEVEL_MAX      1000

typedef struct {
  uint32_t ms;
  int8_t rssi;
  int8_t peak_rssi;
} wifi_signal_sample_t;

/** Owner supplies storage (PSRAM for bulk trackers) and synchronizes access. */
typedef struct {
  wifi_signal_sample_t samples[WIFI_SIGNAL_TRACKER_CAPACITY];
  uint16_t head;
  uint16_t count;
  uint32_t bucket_start_ms;
} wifi_signal_tracker_t;

typedef struct {
  bool valid;
  bool stable;
  int16_t rssi;
  int8_t raw_rssi;
  uint32_t age_ms;
  uint16_t sample_count;
  /** Chronological oldest -> newest, peak per 200 ms bin relative to read time. */
  int8_t history[WIFI_SIGNAL_HISTORY_COUNT];
  bool history_valid[WIFI_SIGNAL_HISTORY_COUNT];
} wifi_signal_reading_t;

/** Initialize/reset without allocation; no sample exists until push. */
void wifi_signal_tracker_init(wifi_signal_tracker_t *tracker);
void wifi_signal_tracker_reset(wifi_signal_tracker_t *tracker);
/**
 * O(1). Retains one representative per 32 ms: newest RSSI/time and the bucket's
 * peak. 128 representatives retain over 4 s at full rate, covering all history
 * bins. now_ms is monotonic milliseconds with natural uint32 wrap.
 */
void wifi_signal_tracker_push(wifi_signal_tracker_t *tracker, int8_t rssi, uint32_t now_ms);
/**
 * Read a synchronized snapshot outside IRQ/radio critical sections. Median uses
 * the 500 ms before the last real sample, expanded to 1 s when fewer than five
 * samples exist. Silence holds that median, but never refreshes its age.
 * valid ends at 3000 ms; stable needs three samples spanning at least 200 ms.
 */
void wifi_signal_tracker_read(const wifi_signal_tracker_t *tracker,
                              uint32_t now_ms,
                              wifi_signal_reading_t *out_reading);
/**
 * Map valid RSSI to 0..1000: absolute -100..+10 dBm, or reference +/-12 dB.
 * Quantizes to 3 dB and holds until movement exceeds 3.5 dB. held_dbm remains
 * absolute RSSI; set *held_valid=false when changing target/reference mode.
 * Invalid readings clear held_valid and return zero; caller selects confidence gates.
 */
uint16_t wifi_signal_cue_level(const wifi_signal_reading_t *reading,
                               bool reference_enabled,
                               int16_t reference_dbm,
                               int16_t *held_dbm,
                               bool *held_valid);

#ifdef __cplusplus
}
#endif

#endif // WIFI_SIGNAL_TRACKER_H
