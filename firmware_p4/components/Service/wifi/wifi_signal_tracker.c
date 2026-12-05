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

#include "wifi_signal_tracker.h"

#include <stddef.h>

#define SIGNAL_WINDOW_MS              500
#define SIGNAL_EXTENDED_WINDOW_MS     1000
#define SIGNAL_PREFERRED_SAMPLES      5
#define SIGNAL_STABLE_SAMPLES         3
#define SIGNAL_STABLE_SPAN_MS         200
#define SIGNAL_CUE_MIN_DBM            (-100)
#define SIGNAL_CUE_MAX_DBM            10
#define SIGNAL_CUE_REFERENCE_SPAN_DB  12
#define SIGNAL_CUE_STEP_DB            3
#define SIGNAL_CUE_HYSTERESIS_HALF_DB 7
#define SIGNAL_HALF_DB_SCALE          2

static const char *TAG = "WIFI_SIGNAL_TRACKER";

static void sort_rssi(int8_t *values, uint16_t count);
static uint16_t collect_window(const wifi_signal_tracker_t *tracker,
                               uint32_t window_ms,
                               int8_t *out_values,
                               uint32_t *out_span_ms);
static int32_t quantize(int32_t value, int32_t anchor);

void wifi_signal_tracker_init(wifi_signal_tracker_t *tracker) {
  (void)TAG;
  wifi_signal_tracker_reset(tracker);
}

void wifi_signal_tracker_reset(wifi_signal_tracker_t *tracker) {
  if (tracker == NULL)
    return;
  tracker->head = 0;
  tracker->count = 0;
  tracker->bucket_start_ms = 0;
}

void wifi_signal_tracker_push(wifi_signal_tracker_t *tracker, int8_t rssi, uint32_t now_ms) {
  if (tracker == NULL)
    return;
  uint16_t head = tracker->head % WIFI_SIGNAL_TRACKER_CAPACITY;
  if (tracker->count > 0 && now_ms - tracker->bucket_start_ms < WIFI_SIGNAL_SAMPLE_INTERVAL_MS) {
    uint16_t latest = (head + WIFI_SIGNAL_TRACKER_CAPACITY - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
    tracker->samples[latest].ms = now_ms;
    tracker->samples[latest].rssi = rssi;
    if (rssi > tracker->samples[latest].peak_rssi)
      tracker->samples[latest].peak_rssi = rssi;
    return;
  }
  tracker->samples[head] = (wifi_signal_sample_t){.ms = now_ms, .rssi = rssi, .peak_rssi = rssi};
  tracker->bucket_start_ms = now_ms;
  tracker->head = (head + 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
  if (tracker->count < WIFI_SIGNAL_TRACKER_CAPACITY)
    ++tracker->count;
}

void wifi_signal_tracker_read(const wifi_signal_tracker_t *tracker,
                              uint32_t now_ms,
                              wifi_signal_reading_t *out_reading) {
  if (out_reading == NULL)
    return;
  *out_reading = (wifi_signal_reading_t){.age_ms = UINT32_MAX};
  if (tracker == NULL || tracker->count == 0)
    return;
  uint16_t head = tracker->head % WIFI_SIGNAL_TRACKER_CAPACITY;
  uint16_t latest = (head + WIFI_SIGNAL_TRACKER_CAPACITY - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
  out_reading->raw_rssi = tracker->samples[latest].rssi;
  out_reading->age_ms = now_ms - tracker->samples[latest].ms;
  out_reading->valid = out_reading->age_ms < WIFI_SIGNAL_STALE_MS;

  int8_t values[WIFI_SIGNAL_TRACKER_CAPACITY];
  uint32_t span_ms;
  uint16_t count = collect_window(tracker, SIGNAL_WINDOW_MS, values, &span_ms);
  if (count < SIGNAL_PREFERRED_SAMPLES)
    count = collect_window(tracker, SIGNAL_EXTENDED_WINDOW_MS, values, &span_ms);
  out_reading->sample_count = count;
  if (count > 0) {
    sort_rssi(values, count);
    if (count % SIGNAL_HALF_DB_SCALE != 0)
      out_reading->rssi = values[count / SIGNAL_HALF_DB_SCALE];
    else {
      int16_t sum = values[count / SIGNAL_HALF_DB_SCALE - 1] + values[count / SIGNAL_HALF_DB_SCALE];
      out_reading->rssi = (sum + (sum < 0 ? -1 : 1)) / SIGNAL_HALF_DB_SCALE;
    }
  }
  out_reading->stable =
      out_reading->valid && count >= SIGNAL_STABLE_SAMPLES && span_ms >= SIGNAL_STABLE_SPAN_MS;

  uint16_t retained =
      tracker->count < WIFI_SIGNAL_TRACKER_CAPACITY ? tracker->count : WIFI_SIGNAL_TRACKER_CAPACITY;
  for (uint16_t i = 0; i < retained; ++i) {
    uint16_t index = (head + WIFI_SIGNAL_TRACKER_CAPACITY - i - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
    const wifi_signal_sample_t *sample = &tracker->samples[index];
    uint32_t age = now_ms - sample->ms;
    if (age >= WIFI_SIGNAL_HISTORY_COUNT * WIFI_SIGNAL_HISTORY_BIN_MS)
      continue;
    uint16_t bin = WIFI_SIGNAL_HISTORY_COUNT - 1 - age / WIFI_SIGNAL_HISTORY_BIN_MS;
    if (!out_reading->history_valid[bin] || sample->peak_rssi > out_reading->history[bin])
      out_reading->history[bin] = sample->peak_rssi;
    out_reading->history_valid[bin] = true;
  }
}

uint16_t wifi_signal_cue_level(const wifi_signal_reading_t *reading,
                               bool reference_enabled,
                               int16_t reference_dbm,
                               int16_t *held_dbm,
                               bool *held_valid) {
  if (reading == NULL || !reading->valid || held_dbm == NULL || held_valid == NULL) {
    if (held_valid != NULL)
      *held_valid = false;
    return 0;
  }
  int32_t difference = *held_valid ? (int32_t)reading->rssi - *held_dbm : 0;
  if (difference < 0)
    difference = -difference;
  if (!*held_valid || difference * SIGNAL_HALF_DB_SCALE >= SIGNAL_CUE_HYSTERESIS_HALF_DB) {
    int32_t next = quantize(reading->rssi, reference_enabled ? reference_dbm : 0);
    if (next < INT16_MIN)
      next = INT16_MIN;
    if (next > INT16_MAX)
      next = INT16_MAX;
    *held_dbm = (int16_t)next;
    *held_valid = true;
  }
  int32_t lower =
      reference_enabled ? reference_dbm - SIGNAL_CUE_REFERENCE_SPAN_DB : SIGNAL_CUE_MIN_DBM;
  int32_t upper =
      reference_enabled ? reference_dbm + SIGNAL_CUE_REFERENCE_SPAN_DB : SIGNAL_CUE_MAX_DBM;
  int32_t value = *held_dbm;
  if (value <= lower)
    return 0;
  if (value >= upper)
    return WIFI_SIGNAL_CUE_LEVEL_MAX;
  int32_t span = upper - lower;
  return (uint16_t)(((value - lower) * WIFI_SIGNAL_CUE_LEVEL_MAX + span / SIGNAL_HALF_DB_SCALE) /
                    span);
}

static void sort_rssi(int8_t *values, uint16_t count) {
  for (uint16_t i = 1; i < count; ++i) {
    int8_t value = values[i];
    uint16_t at = i;
    while (at > 0 && values[at - 1] > value) {
      values[at] = values[at - 1];
      --at;
    }
    values[at] = value;
  }
}

static uint16_t collect_window(const wifi_signal_tracker_t *tracker,
                               uint32_t window_ms,
                               int8_t *out_values,
                               uint32_t *out_span_ms) {
  uint16_t head = tracker->head % WIFI_SIGNAL_TRACKER_CAPACITY;
  uint16_t latest = (head + WIFI_SIGNAL_TRACKER_CAPACITY - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
  uint32_t newest_ms = tracker->samples[latest].ms;
  uint16_t retained =
      tracker->count < WIFI_SIGNAL_TRACKER_CAPACITY ? tracker->count : WIFI_SIGNAL_TRACKER_CAPACITY;
  uint16_t count = 0;
  *out_span_ms = 0;
  for (uint16_t i = 0; i < retained; ++i) {
    uint16_t index = (head + WIFI_SIGNAL_TRACKER_CAPACITY - i - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
    uint32_t age = newest_ms - tracker->samples[index].ms;
    if (age > window_ms)
      continue;
    out_values[count++] = tracker->samples[index].rssi;
    if (age > *out_span_ms)
      *out_span_ms = age;
  }
  return count;
}

static int32_t quantize(int32_t value, int32_t anchor) {
  int32_t delta = value - anchor;
  int32_t magnitude = delta < 0 ? -delta : delta;
  int32_t steps = (magnitude + SIGNAL_CUE_STEP_DB / SIGNAL_HALF_DB_SCALE) / SIGNAL_CUE_STEP_DB;
  return anchor + (delta < 0 ? -steps : steps) * SIGNAL_CUE_STEP_DB;
}
