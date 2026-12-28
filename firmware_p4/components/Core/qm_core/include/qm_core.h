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

#ifndef QM_CORE_H
#define QM_CORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "wardrive_gps.h"
#include "qm_radio_core.h"
#ifdef __cplusplus
extern "C" {
#endif
#define QM_DEVICE_CAPACITY   2048
#define QM_RECENT_CAPACITY   8
#define QM_ALERT_CAPACITY    8
#define QM_PATTERN_COUNT     8
#define QM_NAME_BYTES        34
#define QM_REASON_BYTES      96
#define QM_BLE_BYTES         64
#define QM_GPS_HISTORY       16
#define QM_GPS_MAX_AGE_MS    3000U
#define QM_ROW_INTERVAL_MS   30000U
#define QM_WIRE_MAGIC        0x31484d51U
#define QM_WIRE_VERSION      2U
#define QM_WIRE_RECORDS      6
#define QM_WIRE_BYTES        1024
#define QM_FLAG_USB_DISABLED 64U
#define QM_FLAG_RECORD       1U
#define QM_FLAG_AMPLIFIER    2U
#define QM_FLAG_RADIO_OK     4U
#define QM_FLAG_BLE_OK       8U
#define QM_FLAG_SCANNING     16U
#define QM_FLAG_DRAINED      32U
#define QM_WIFI              1U
#define QM_BLE               2U
#define QM_LORA              3U
#define QM_CUSTOM_CATEGORY   19U
#define QM_KARR_CATEGORY     22U
#define QM_CATEGORY_COUNT    23U
#pragma pack(push, 1)
typedef struct {
  uint8_t source, address_type;
  int8_t rssi;
  uint8_t auth;
  uint16_t channel;
  uint8_t adv_length, reserved;
  uint32_t received_ms, sequence;
  uint8_t mac[6];
  char name[QM_NAME_BYTES];
  uint8_t adv[QM_BLE_BYTES];
} qm_observation_t;
typedef struct {
  uint32_t magic;
  uint16_t version, bytes;
  uint32_t sequence, acknowledgement, epoch, now_ms, dropped, flags;
  uint16_t count, command;
  qm_observation_t records[QM_WIRE_RECORDS];
  uint8_t padding[264];
  uint32_t crc;
} qm_wire_t;
#pragma pack(pop)
typedef struct {
  uint8_t category, confidence;
  char reason[QM_REASON_BYTES];
} qm_match_t;
typedef struct {
  qm_observation_t observation;
  qm_match_t match;
  bool located;
  wardrive_fix_t fix;
  uint32_t id;
} qm_alert_t;
typedef struct {
  uint8_t mac[6], source, address_type;
  uint32_t last_seen_ms, last_saved_ms, alert_mask, run_started_ms;
  uint16_t hits;
  uint8_t run_category;
  bool seen, silenced;
  bool saved, saved_located;
} qm_device_t;
typedef struct {
  uint32_t categories;
  uint32_t gps_baud, repeat_after_s;
  int8_t min_rssi;
  uint8_t min_confidence;
  char patterns[QM_PATTERN_COUNT][QM_NAME_BYTES];
  char ignore[QM_PATTERN_COUNT][QM_NAME_BYTES];
} qm_config_t;
typedef bool (*qm_record_cb_t)(const qm_observation_t *, const wardrive_fix_t *, void *);
typedef bool (*qm_alert_cb_t)(const qm_alert_t *, void *);
typedef struct {
  bool running, paused, quiet, storage_ok, radio_ok, ble_ok, gps_online, has_fix, saturated;
  uint32_t started_ms, elapsed_s, observations, wifi_unique, ble_unique, rows_saved;
  uint32_t unlocated, storage_errors, dropped, invalid, alert_count, gps_errors, gps_baud;
  qm_lora_view_t lora;
  qm_sdr_view_t sdr;
  bool finishing, power_ok;
  uint32_t quiet_until_ms, alert_suppressed;
  wardrive_fix_t fix;
  qm_observation_t recent[QM_RECENT_CAPACITY];
  qm_alert_t alerts[QM_ALERT_CAPACITY];
  uint8_t recent_count, alerts_count;
  char message[96];
} qm_snapshot_t;
typedef struct {
  qm_snapshot_t view;
  qm_config_t config;
  wardrive_gps_t gps;
  wardrive_fix_t fixes[QM_GPS_HISTORY];
  qm_device_t devices[QM_DEVICE_CAPACITY];
  uint16_t device_count;
  uint8_t fix_head, fix_count;
  uint32_t flood_times[QM_CATEGORY_COUNT][16], flood_muted[QM_CATEGORY_COUNT];
  uint8_t flood_count[QM_CATEGORY_COUNT];
  qm_record_cb_t record;
  qm_alert_cb_t alert;
  void *context;
} qm_core_t;
void qm_config_defaults(qm_config_t *config);
void qm_core_init(qm_core_t *core, const qm_config_t *config);
void qm_core_start(qm_core_t *core, uint32_t now_ms);
void qm_core_stop(qm_core_t *core);
void qm_core_quiet(qm_core_t *core, uint32_t now_ms);
bool qm_core_ignore_alert(qm_core_t *core, uint32_t id);
bool qm_match_pattern(const char *pattern, const char *value);
bool qm_core_position(const qm_core_t *core, uint32_t received_ms, wardrive_fix_t *fix);
void qm_core_nmea(qm_core_t *core, const char *bytes, size_t length, uint32_t now_ms);
void qm_core_tick(qm_core_t *core, uint32_t now_ms);
void qm_core_radio_alert(qm_core_t *core, const qm_radio_event_t *event);
bool qm_core_observe(qm_core_t *core, const qm_observation_t *observation);
bool qm_core_observe_with_fix(qm_core_t *core,
                              const qm_observation_t *observation,
                              const wardrive_fix_t *fix);
qm_match_t qm_classify(const qm_observation_t *observation, const qm_config_t *config);
const char *qm_category_label(uint8_t category);
bool qm_csv_row(const qm_observation_t *observation,
                const wardrive_fix_t *fix,
                char *output,
                size_t capacity);
uint32_t qm_crc32(const void *data, size_t length);
void qm_wire_seal(qm_wire_t *frame);
bool qm_wire_valid(const qm_wire_t *frame);
#ifdef __cplusplus
}
#endif
#endif
