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

#include "qm_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#define QM_DEFAULT_BAUD       9600U
#define QM_DEFAULT_RSSI       (-100)
#define QM_DEFAULT_CONFIDENCE 1U
#define QM_FLOCK_CATEGORY     1U
#define QM_AXON_CATEGORY      2U
#define QM_GLASSES_CATEGORY   3U
#define QM_SECONDS_MS         1000U
#define QM_EVIDENCE_RUN_MS    30000U
#define QM_EVIDENCE_MIN_MS    400U
#define QM_FIXED_ALERT_MASK \
  ((1UL << 1) | (1UL << 5) | (1UL << 8) | (1UL << 9) | (1UL << 13) | (1UL << 18))
_Static_assert(sizeof(qm_observation_t) == 120, "wire record size");
_Static_assert(sizeof(qm_wire_t) == QM_WIRE_BYTES, "wire frame size");

void qm_config_defaults(qm_config_t *config) {
  memset(config, 0, sizeof(*config));
  config->categories = (1UL << QM_FLOCK_CATEGORY) | (1UL << QM_AXON_CATEGORY) |
                       (1UL << QM_GLASSES_CATEGORY) | (1UL << QM_CUSTOM_CATEGORY) |
                       (1UL << QM_KARR_CATEGORY);
  config->repeat_after_s = 900;
  config->gps_baud = QM_DEFAULT_BAUD;
  config->min_rssi = QM_DEFAULT_RSSI;
  config->min_confidence = QM_DEFAULT_CONFIDENCE;
}

void qm_core_init(qm_core_t *core, const qm_config_t *config) {
  memset(core, 0, sizeof(*core));
  if (config != NULL)
    core->config = *config;
  else
    qm_config_defaults(&core->config);
  wardrive_gps_init(&core->gps);
  snprintf(core->view.message, sizeof(core->view.message), "Ready to start");
}

void qm_core_start(qm_core_t *core, uint32_t now_ms) {
  if (core->view.running)
    return;
  bool radio_ok = core->view.radio_ok, ble_ok = core->view.ble_ok;
  bool storage_ok = core->view.storage_ok, quiet = core->view.quiet;
  qm_lora_view_t lora = core->view.lora;
  qm_sdr_view_t sdr = core->view.sdr;
  uint32_t quiet_until = core->view.quiet_until_ms;
  memset(&core->view, 0, sizeof(core->view));
  core->view.quiet_until_ms = quiet_until;
  core->view.lora = lora;
  core->view.sdr = sdr;
  memset(core->devices, 0, sizeof(core->devices));
  core->device_count = 0;
  memset(core->flood_times, 0, sizeof(core->flood_times));
  memset(core->flood_count, 0, sizeof(core->flood_count));
  memset(core->flood_muted, 0, sizeof(core->flood_muted));
  core->view.running = true;
  core->view.started_ms = now_ms;
  core->view.radio_ok = radio_ok;
  core->view.ble_ok = ble_ok;
  core->view.storage_ok = storage_ok;
  core->view.quiet = quiet;
  snprintf(core->view.message, sizeof(core->view.message), "Recording");
  qm_core_tick(core, now_ms);
}

void qm_core_stop(qm_core_t *core) {
  core->view.running = false;
  core->view.paused = false;
  snprintf(core->view.message,
           sizeof(core->view.message),
           "%s",
           core->view.storage_ok ? "Session saved" : "Stopped - check storage");
}

void qm_core_tick(qm_core_t *core, uint32_t now_ms) {
  if (core->view.quiet && (int32_t)(now_ms - core->view.quiet_until_ms) >= 0)
    core->view.quiet = false;
  if (core->view.running)
    core->view.elapsed_s = (now_ms - core->view.started_ms) / QM_SECONDS_MS;
  core->view.gps_online =
      core->gps.valid_frames > 0 && now_ms - core->gps.last_frame_ms <= QM_GPS_MAX_AGE_MS;
  core->view.gps_errors = core->gps.checksum_errors + core->gps.malformed;
  core->view.gps_baud = core->config.gps_baud;
  core->view.has_fix = wardrive_gps_fix(&core->gps, now_ms, &core->view.fix);
}

void qm_core_nmea(qm_core_t *core, const char *bytes, size_t length, uint32_t now_ms) {
  for (size_t i = 0; i < length; i++) {
    uint32_t frames_before = core->gps.valid_frames;
    wardrive_gps_feed(&core->gps, (uint8_t)bytes[i], now_ms);
    if (bytes[i] != '\n')
      continue;
    wardrive_fix_t fix;
    if (!wardrive_gps_fix(&core->gps, now_ms, &fix)) {
      bool rejected = !core->gps.rmc.valid || !core->gps.gga.valid ||
                      core->gps.gga.satellites < 4 || core->gps.gga.hdop <= 0 ||
                      core->gps.gga.hdop > WARDRIVE_GPS_MAX_HDOP;
      if (!rejected || core->gps.valid_frames == frames_before || !core->fix_count)
        continue;
      fix.received_ms = now_ms;
    }
    uint8_t previous = (core->fix_head + QM_GPS_HISTORY - 1) % QM_GPS_HISTORY;
    if (core->fix_count && core->fixes[previous].valid == fix.valid &&
        core->fixes[previous].received_ms == fix.received_ms &&
        core->fixes[previous].epoch_ms == fix.epoch_ms)
      continue;
    core->fixes[core->fix_head] = fix;
    core->fix_head = (core->fix_head + 1) % QM_GPS_HISTORY;
    if (core->fix_count < QM_GPS_HISTORY)
      core->fix_count++;
  }
  qm_core_tick(core, now_ms);
}

bool qm_core_position(const qm_core_t *core, uint32_t received_ms, wardrive_fix_t *fix) {
  uint32_t best = QM_GPS_MAX_AGE_MS + 1;
  memset(fix, 0, sizeof(*fix));
  for (size_t i = 0; i < core->fix_count; i++) {
    const wardrive_fix_t *candidate =
        &core->fixes[(core->fix_head + QM_GPS_HISTORY - 1 - i) % QM_GPS_HISTORY];
    uint32_t age = received_ms - candidate->received_ms;
    if (age < best) {
      best = age;
      *fix = *candidate;
    }
  }
  return best <= QM_GPS_MAX_AGE_MS && fix->valid;
}

static qm_device_t *device(qm_core_t *core, const qm_observation_t *observation) {
  for (uint16_t i = 0; i < core->device_count; i++) {
    qm_device_t *entry = &core->devices[i];
    if (entry->source == observation->source && entry->address_type == observation->address_type &&
        memcmp(entry->mac, observation->mac, sizeof(entry->mac)) == 0)
      return entry;
  }
  if (core->device_count == QM_DEVICE_CAPACITY) {
    core->view.saturated = true;
    return NULL;
  }
  qm_device_t *entry = &core->devices[core->device_count++];
  memcpy(entry->mac, observation->mac, sizeof(entry->mac));
  entry->source = observation->source;
  entry->address_type = observation->address_type;
  if (observation->source == QM_WIFI)
    core->view.wifi_unique++;
  else if (observation->source == QM_BLE)
    core->view.ble_unique++;
  return entry;
}

static void clean_name(char *name) {
  for (size_t i = 0; name[i];) {
    uint8_t first = (uint8_t)name[i];
    if (first < 32 || first == 127) {
      name[i++] = ' ';
      continue;
    }
    if (first < 128) {
      i++;
      continue;
    }
    size_t width = first >= 0xc2 && first <= 0xdf   ? 2
                   : first >= 0xe0 && first <= 0xef ? 3
                   : first >= 0xf0 && first <= 0xf4 ? 4
                                                    : 0;
    bool valid = width > 0 && i + width < QM_NAME_BYTES;
    for (size_t j = 1; valid && j < width; j++)
      valid = ((uint8_t)name[i + j] & 0xc0) == 0x80;
    if (valid && ((first == 0xe0 && (uint8_t)name[i + 1] < 0xa0) ||
                  (first == 0xed && (uint8_t)name[i + 1] >= 0xa0) ||
                  (first == 0xf0 && (uint8_t)name[i + 1] < 0x90) ||
                  (first == 0xf4 && (uint8_t)name[i + 1] >= 0x90)))
      valid = false;
    if (valid)
      i += width;
    else
      name[i++] = '?';
  }
}

bool qm_core_observe(qm_core_t *core, const qm_observation_t *input) {
  wardrive_fix_t fix = {0};
  qm_core_position(core, input->received_ms, &fix);
  return qm_core_observe_with_fix(core, input, &fix);
}

bool qm_core_observe_with_fix(qm_core_t *core,
                              const qm_observation_t *input,
                              const wardrive_fix_t *provided_fix) {
  if (!core->view.running || core->view.paused)
    return false;
  if (input->adv_length > QM_BLE_BYTES || input->channel > 196 ||
      (input->source != QM_WIFI && input->source != QM_BLE && input->source != QM_LORA)) {
    core->view.invalid++;
    return false;
  }
  qm_observation_t observation = *input;
  observation.name[QM_NAME_BYTES - 1] = 0;
  clean_name(observation.name);
  qm_device_t *entry = device(core, &observation);
  uint32_t now = observation.received_ms;
  if (entry && entry->seen && (int32_t)(now - entry->last_seen_ms) < 0) {
    core->view.invalid++;
    return false;
  }
  bool previously_seen = entry && entry->seen;
  uint32_t away = previously_seen ? now - entry->last_seen_ms : 0;
  if (entry) {
    if (previously_seen && core->config.repeat_after_s &&
        away >= core->config.repeat_after_s * 1000U)
      entry->alert_mask &= QM_FIXED_ALERT_MASK;
    entry->seen = true;
    entry->last_seen_ms = now;
  }
  core->view.observations++;

  memmove(core->view.recent + 1,
          core->view.recent,
          sizeof(core->view.recent[0]) * (QM_RECENT_CAPACITY - 1));
  core->view.recent[0] = observation;
  if (core->view.recent_count < QM_RECENT_CAPACITY)
    core->view.recent_count++;
  wardrive_fix_t fix = {0};
  bool located = provided_fix != NULL && provided_fix->valid && isfinite(provided_fix->latitude) &&
                 isfinite(provided_fix->longitude) && fabs(provided_fix->latitude) <= 90 &&
                 fabs(provided_fix->longitude) <= 180;
  if (located) {
    int32_t age = (int32_t)(observation.received_ms - provided_fix->received_ms);
    located = age >= -(int32_t)QM_GPS_MAX_AGE_MS && age <= (int32_t)QM_GPS_MAX_AGE_MS;
  }
  if (located)
    fix = *provided_fix;
  if (!located)
    core->view.unlocated++;
  bool should_save = entry == NULL || !entry->saved || located != entry->saved_located ||
                     observation.received_ms - entry->last_saved_ms >= QM_ROW_INTERVAL_MS;
  if (should_save && core->record != NULL) {
    if (core->record(&observation, located ? &fix : NULL, core->context)) {
      if (located && observation.source != QM_LORA)
        core->view.rows_saved++;
      if (entry != NULL) {
        entry->saved = true;
        entry->saved_located = located;
        entry->last_saved_ms = observation.received_ms;
      }
    } else {
      core->view.storage_errors++;
      core->view.storage_ok = false;
    }
  }
  qm_match_t match = qm_classify(&observation, &core->config);
  if (entry == NULL)
    return true;
  if (match.category == 0 || match.category >= QM_CATEGORY_COUNT) {
    entry->hits = 0;
    entry->run_category = 0;
    return true;
  }
  bool watch = match.category == QM_CUSTOM_CATEGORY;
  bool qualifies = !entry->silenced && (core->config.categories & (1UL << match.category));
  if (!watch) {
    qualifies = qualifies && match.confidence >= core->config.min_confidence &&
                observation.rssi >= core->config.min_rssi;
    char mac[18];
    snprintf(mac,
             sizeof(mac),
             "%02X:%02X:%02X:%02X:%02X:%02X",
             observation.mac[0],
             observation.mac[1],
             observation.mac[2],
             observation.mac[3],
             observation.mac[4],
             observation.mac[5]);
    for (unsigned i = 0; i < QM_PATTERN_COUNT; i++)
      if (qm_match_pattern(core->config.ignore[i], observation.name) ||
          qm_match_pattern(core->config.ignore[i], mac))
        qualifies = false;
  }
  if (!qualifies) {
    entry->hits = 0;
    entry->run_category = 0;
    return true;
  }
  if (!entry->hits || away > QM_EVIDENCE_RUN_MS ||
      now - entry->run_started_ms > QM_EVIDENCE_RUN_MS || entry->run_category != match.category) {
    entry->run_started_ms = now;
    entry->hits = 0;
    entry->run_category = match.category;
  }
  if (entry->hits < UINT16_MAX)
    entry->hits++;
  bool first = watch || match.category == 1 || match.category == 2 || match.category == 3 ||
               match.category == 7 || match.category == 8 || match.category == 9 ||
               match.category == 13 || match.category == 17 || match.category == 18;
  if (!first && (entry->hits < 2 || now - entry->run_started_ms < QM_EVIDENCE_MIN_MS))
    return true;
  if (entry->alert_mask & (1UL << match.category))
    return true;
  if (!watch && match.category != 1 && match.category != 2 && match.category != 3) {
    unsigned category = match.category, count = core->flood_count[category], kept = 0;
    if (core->flood_muted[category] && (int32_t)(now - core->flood_muted[category]) < 0) {
      core->view.alert_suppressed++;
      return true;
    }
    for (unsigned i = 0; i < count; i++)
      if (now - core->flood_times[category][i] <= 60000U)
        core->flood_times[category][kept++] = core->flood_times[category][i];
    if (kept >= 15) {
      core->flood_muted[category] = now + 300000U;
      core->flood_count[category] = 0;
      core->view.alert_suppressed++;
      snprintf(core->view.message,
               sizeof(core->view.message),
               "%s burst: muted 5 min",
               qm_category_label(category));
      return true;
    }
    core->flood_times[category][kept++] = now;
    core->flood_count[category] = (uint8_t)kept;
  }
  entry->alert_mask |= 1UL << match.category;
  memmove(core->view.alerts + 1,
          core->view.alerts,
          sizeof(core->view.alerts[0]) * (QM_ALERT_CAPACITY - 1));
  qm_alert_t *alert = &core->view.alerts[0];
  memset(alert, 0, sizeof(*alert));
  alert->observation = observation;
  alert->match = match;
  alert->located = located;
  if (located)
    alert->fix = fix;
  alert->id = ++core->view.alert_count;
  if (core->view.alerts_count < QM_ALERT_CAPACITY)
    core->view.alerts_count++;
  if (core->alert != NULL && !core->alert(alert, core->context)) {
    core->view.storage_errors++;
    core->view.storage_ok = false;
  }
  return true;
}

void qm_core_quiet(qm_core_t *core, uint32_t now_ms) {
  core->view.quiet = !core->view.quiet;
  core->view.quiet_until_ms = now_ms + 600000U;
}
bool qm_core_ignore_alert(qm_core_t *core, uint32_t id) {
  for (unsigned i = 0; i < core->view.alerts_count; i++) {
    const qm_alert_t *alert = &core->view.alerts[i];
    if (alert->id != id)
      continue;
    qm_device_t *entry = device(core, &alert->observation);
    if (!entry)
      return false;
    entry->silenced = true;
    return true;
  }
  return false;
}

void qm_core_radio_alert(qm_core_t *core, const qm_radio_event_t *event) {
  if (event->kind != 1 || event->lora.protocol != QM_LORA_LORAWAN || !event->lora.header_valid ||
      event->lora.type < 2 || event->lora.type > 5)
    return;
  qm_observation_t observation = {.source = QM_LORA, .received_ms = event->received_ms};
  observation.rssi = (int8_t)(event->lora.rssi < -128  ? -128
                              : event->lora.rssi > 127 ? 127
                                                       : event->lora.rssi);
  observation.mac[0] = 0x4c;
  observation.mac[1] = 0x57;
  for (unsigned i = 0; i < 4; i++)
    observation.mac[i + 2] = (uint8_t)(event->lora.source >> (24 - i * 8));
  observation.adv_length = event->lora.length > QM_BLE_BYTES ? QM_BLE_BYTES : event->lora.length;
  memcpy(observation.adv, event->lora.bytes, observation.adv_length);
  snprintf(observation.name,
           sizeof(observation.name),
           "LoRaWAN %08lX",
           (unsigned long)event->lora.source);
  qm_core_observe(core, &observation);
}
