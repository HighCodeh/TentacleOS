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

#include "host_link_quartermaster.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "quartermaster_service.h"
#include "quartermaster_commands.h"
#include "quartermaster_radio.h"
#include "quartermaster_node.h"
#include "quartermaster_preferences.h"
#include "quartermaster_upload.h"
#include "spi_protocol.h"

#define QM_HOST_VERSION        1U
#define QM_HOST_PAYLOAD_BYTES  1U
#define QM_HOST_REPLY_BYTES    1024U
#define QM_HOST_START          0U
#define QM_HOST_STOP           1U
#define QM_HOST_PAUSE          2U
#define QM_HOST_QUIET          3U
#define QM_HOST_BAUD           4U
#define QM_HOST_KEY_SET        5U
#define QM_HOST_KEY_HEADER     2U
#define QM_HOST_KEYS_PAGE      17U
#define QM_HOST_SUMMARY        0U
#define QM_HOST_ALERT_FIRST    1U
#define QM_HOST_RECENT_FIRST   (QM_HOST_ALERT_FIRST + QM_ALERT_CAPACITY)
#define QM_HOST_UPLOAD_PAGE    18U
#define QM_HOST_LORA_PAGE      19U
#define QM_HOST_SDR_PAGE       20U
#define QM_HOST_PACKET_FIRST   21U
#define QM_HOST_AIRCRAFT_FIRST (QM_HOST_PACKET_FIRST + QM_LORA_HISTORY)
#define QM_HOST_THEME_PAGE     41U
#define QM_HOST_NODE_PAGE      42U
#define QM_HOST_PAGE_COUNT     43U
#define QM_HOST_US_PER_MS      1000U
static const char *TAG = "HOST_QUARTERMASTER";

static bool node_json(cJSON *json) {
  qm_node_view_t node;
  quartermaster_node_snapshot(&node);
  bool ok = true;
#define NODE_NUMBER(member) ok = (cJSON_AddNumberToObject(json, #member, node.member) != NULL) && ok
  NODE_NUMBER(version);
  NODE_NUMBER(kind);
  NODE_NUMBER(state);
  NODE_NUMBER(active);
  NODE_NUMBER(owner);
  NODE_NUMBER(channel);
  NODE_NUMBER(pending);
  NODE_NUMBER(observed);
  NODE_NUMBER(sent);
  NODE_NUMBER(persisted);
  NODE_NUMBER(rejected);
  NODE_NUMBER(dropped);
  NODE_NUMBER(invalid);
  NODE_NUMBER(radio_errors);
#undef NODE_NUMBER
  ok = (cJSON_AddStringToObject(json, "message", node.message) != NULL) && ok;
  cJSON *cores = cJSON_AddArrayToObject(json, "cores");
  if (!cores)
    return false;
  for (unsigned i = 0; i < node.count && i < QM_NODE_CORES; i++) {
    char address[18];
    const uint8_t *m = node.candidates[i];
    snprintf(address,
             sizeof(address),
             "%02X:%02X:%02X:%02X:%02X:%02X",
             m[0],
             m[1],
             m[2],
             m[3],
             m[4],
             m[5]);
    cJSON *item = cJSON_CreateObject();
    if (!item)
      return false;
    if (!cJSON_AddStringToObject(item, "address", address) ||
        !cJSON_AddNumberToObject(item, "rssi", node.rssi[i]) ||
        !cJSON_AddItemToArray(cores, item)) {
      cJSON_Delete(item);
      return false;
    }
  }
  return ok;
}
static uint32_t read_u32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static bool upload_json(cJSON *json) {
  qm_upload_view_t view;
  quartermaster_upload_snapshot(&view);
  bool ok = true;
#define UP_FIELD(name, value) ok = (cJSON_AddNumberToObject(json, name, value) != NULL) && ok
  UP_FIELD("version", 1);
  UP_FIELD("busy", view.busy);
  UP_FIELD("listing", view.listing);
  UP_FIELD("more", view.more);
  UP_FIELD("cursor", view.cursor);
  UP_FIELD("list_error", view.list_error);
  UP_FIELD("owner", view.owner);
  UP_FIELD("file_id", view.file_id);
  UP_FIELD("total", view.total);
  UP_FIELD("site", view.site);
  UP_FIELD("state", view.upload.state);
  UP_FIELD("error", view.upload.error);
  UP_FIELD("sent", view.upload.sent);
  UP_FIELD("http", view.upload.http_status);
#undef UP_FIELD
  ok = (cJSON_AddStringToObject(json, "receipt", view.upload.receipt) != NULL) && ok;
  cJSON *logs = cJSON_AddArrayToObject(json, "logs");
  if (!logs)
    return false;
  for (unsigned i = 0; i < view.count; i++) {
    cJSON *row = cJSON_CreateObject();
    if (!row)
      return false;
    if (!cJSON_AddNumberToObject(row, "id", view.logs[i].id) ||
        !cJSON_AddNumberToObject(row, "bytes", view.logs[i].bytes) ||
        !cJSON_AddNumberToObject(row, "modified", view.logs[i].modified) ||
        !cJSON_AddItemToArray(logs, row)) {
      cJSON_Delete(row);
      return false;
    }
  }
  return ok;
}
static bool radio_json(cJSON *json, const qm_snapshot_t *view, unsigned page) {
  bool ok = cJSON_AddNumberToObject(json, "version", 1) != NULL;
#define RADIO_NUM(name, value)  ok = (cJSON_AddNumberToObject(json, name, value) != NULL) && ok
#define RADIO_TEXT(name, value) ok = (cJSON_AddStringToObject(json, name, value) != NULL) && ok
  if (page == QM_HOST_LORA_PAGE) {
    const qm_lora_view_t *radio = &view->lora;
    const qm_lora_profile_t *profile = qm_lora_profile(radio->profile);
    RADIO_NUM("state", radio->state);
    RADIO_NUM("owner", quartermaster_radio_owner(false));
    RADIO_NUM("profile", radio->profile);
    RADIO_TEXT("preset", profile->name);
    RADIO_NUM("frequency_hz", profile->frequency_hz);
    RADIO_NUM("bandwidth_khz", profile->bandwidth_khz);
    RADIO_NUM("sf", profile->spreading_factor);
    RADIO_NUM("packets", radio->packets);
    RADIO_NUM("errors", radio->errors);
    RADIO_NUM("malformed", radio->malformed);
    RADIO_NUM("dropped", radio->dropped);
    RADIO_NUM("count", radio->recent_count);
    RADIO_TEXT("message", radio->message);
  } else if (page == QM_HOST_SDR_PAGE) {
    const qm_sdr_view_t *radio = &view->sdr;
    RADIO_NUM("state", radio->state);
    RADIO_NUM("owner", quartermaster_radio_owner(true));
    RADIO_NUM("mode", radio->mode);
    RADIO_NUM("frequency_hz", radio->frequency_hz);
    RADIO_NUM("sample_rate", radio->sample_rate);
    RADIO_NUM("tune_step_hz", radio->tune_step_hz);
    RADIO_NUM("manual_gain", radio->manual_gain);
    RADIO_NUM("gain_tenth_db", radio->gain_tenth_db);
    RADIO_NUM("blocks", radio->blocks);
    RADIO_NUM("dropped", radio->dropped);
    RADIO_NUM("crc_errors", radio->crc_errors);
    RADIO_NUM("messages", radio->messages);
    RADIO_NUM("count", radio->aircraft_count);
    RADIO_NUM("peak_dbfs", radio->peak_dbfs);
    RADIO_NUM("peak_offset_hz", radio->peak_offset_hz);
    RADIO_TEXT("message", radio->message);
    cJSON *bins = cJSON_AddArrayToObject(json, "spectrum");
    if (bins == NULL)
      return false;
    for (unsigned i = 0; i < QM_SDR_BINS; i++) {
      cJSON *bin = cJSON_CreateNumber(radio->spectrum[i]);
      if (bin == NULL || !cJSON_AddItemToArray(bins, bin)) {
        cJSON_Delete(bin);
        return false;
      }
    }
  } else if (page < QM_HOST_AIRCRAFT_FIRST) {
    unsigned index = page - QM_HOST_PACKET_FIRST;
    RADIO_NUM("present", index < view->lora.recent_count);
    if (index < view->lora.recent_count) {
      const qm_lora_packet_t *packet = &view->lora.recent[index];
      RADIO_NUM("received_ms", packet->received_ms);
      RADIO_NUM("frequency_hz", packet->frequency_hz);
      RADIO_NUM("source", packet->source);
      RADIO_NUM("destination", packet->destination);
      RADIO_NUM("packet_id", packet->packet_id);
      RADIO_NUM("length", packet->length);
      RADIO_NUM("rssi", packet->rssi);
      RADIO_NUM("snr", packet->snr);
      RADIO_NUM("protocol", packet->protocol);
      RADIO_NUM("header_valid", packet->header_valid);
      RADIO_NUM("type", packet->type);
      char bytes[QM_LORA_BYTES * 2U + 1U];
      for (unsigned i = 0; i < packet->length; i++)
        snprintf(bytes + i * 2U, 3U, "%02x", packet->bytes[i]);
      bytes[packet->length * 2U] = 0;
      RADIO_TEXT("bytes", bytes);
    }
  } else {
    unsigned index = page - QM_HOST_AIRCRAFT_FIRST;
    RADIO_NUM("present", index < view->sdr.aircraft_count);
    if (index < view->sdr.aircraft_count) {
      const qm_aircraft_t *aircraft = &view->sdr.aircraft[index];
      RADIO_NUM("icao", aircraft->icao);
      RADIO_TEXT("callsign", aircraft->callsign);
      RADIO_NUM("messages", aircraft->messages);
      RADIO_NUM("has_altitude", aircraft->has_altitude);
      RADIO_NUM("altitude_ft", aircraft->altitude_ft);
      RADIO_NUM("seen_age_ms", view->sdr.now_ms - aircraft->last_seen_ms);
      RADIO_NUM("has_position", aircraft->has_position);
      if (aircraft->has_position) {
        RADIO_NUM("latitude", aircraft->latitude);
        RADIO_NUM("longitude", aircraft->longitude);
        RADIO_NUM("position_age_ms", view->sdr.now_ms - aircraft->position_ms);
      }
    }
  }
#undef RADIO_NUM
#undef RADIO_TEXT
  return ok;
}
static bool observation_json(cJSON *json, const qm_observation_t *observation) {
  char address[18];
  snprintf(address,
           sizeof(address),
           "%02X:%02X:%02X:%02X:%02X:%02X",
           observation->mac[0],
           observation->mac[1],
           observation->mac[2],
           observation->mac[3],
           observation->mac[4],
           observation->mac[5]);
  return cJSON_AddStringToObject(json, "name", observation->name) != NULL &&
         cJSON_AddStringToObject(json, "address", address) != NULL &&
         cJSON_AddNumberToObject(json, "source", observation->source) != NULL &&
         cJSON_AddNumberToObject(json, "rssi", observation->rssi) != NULL &&
         cJSON_AddNumberToObject(json, "channel", observation->channel) != NULL &&
         cJSON_AddNumberToObject(json, "received_ms", observation->received_ms) != NULL;
}
static bool summary(cJSON *json, const qm_snapshot_t *view) {
  uint32_t now = (uint32_t)(esp_timer_get_time() / QM_HOST_US_PER_MS);
  bool ok = cJSON_AddNumberToObject(json, "version", QM_HOST_VERSION) != NULL;
#define QM_FIELD(name, member) \
  ok = (cJSON_AddNumberToObject(json, name, view->member) != NULL) && ok
  QM_FIELD("running", running);
  QM_FIELD("finishing", finishing);
  QM_FIELD("paused", paused);
  QM_FIELD("quiet", quiet);
  QM_FIELD("gps", has_fix);
  QM_FIELD("gps_online", gps_online);
  QM_FIELD("storage", storage_ok);
  QM_FIELD("wifi", radio_ok);
  QM_FIELD("ble", ble_ok);
  QM_FIELD("wifi_unique", wifi_unique);
  QM_FIELD("ble_unique", ble_unique);
  QM_FIELD("rows", rows_saved);
  QM_FIELD("observations", observations);
  QM_FIELD("unlocated", unlocated);
  QM_FIELD("alerts", alert_count);
  QM_FIELD("storage_errors", storage_errors);
  QM_FIELD("dropped", dropped);
  QM_FIELD("invalid", invalid);
  QM_FIELD("elapsed_s", elapsed_s);
  QM_FIELD("baud", gps_baud);
  QM_FIELD("saturated", saturated);
  QM_FIELD("recent_count", recent_count);
  QM_FIELD("alert_pages", alerts_count);
  QM_FIELD("gps_errors", gps_errors);
  QM_FIELD("alert_suppressed", alert_suppressed);
#undef QM_FIELD
  ok = (cJSON_AddNumberToObject(json,
                                "quiet_s",
                                view->quiet && (int32_t)(view->quiet_until_ms - now) > 0
                                    ? (view->quiet_until_ms - now + 999U) / 1000U
                                    : 0) != NULL) &&
       ok;
  ok = (cJSON_AddNumberToObject(json, "active", quartermaster_service_active()) != NULL) && ok;
  ok = (cJSON_AddNumberToObject(json, "owner", quartermaster_service_owner()) != NULL) && ok;
  ok = (cJSON_AddStringToObject(json, "message", view->message) != NULL) && ok;
  if (view->has_fix) {
    ok = (cJSON_AddNumberToObject(json, "latitude", view->fix.latitude) != NULL) && ok;
    ok = (cJSON_AddNumberToObject(json, "longitude", view->fix.longitude) != NULL) && ok;
    ok = (cJSON_AddNumberToObject(json, "satellites", view->fix.satellites) != NULL) && ok;
    ok = (cJSON_AddNumberToObject(json, "hdop", view->fix.hdop) != NULL) && ok;
    ok = (cJSON_AddNumberToObject(json, "speed_kmh", view->fix.speed_kmh) != NULL) && ok;
    ok = (cJSON_AddNumberToObject(json, "gps_age_ms", now - view->fix.received_ms) != NULL) && ok;
  }
  return ok;
}
uint8_t quartermaster_command_handle(quartermaster_owner_t owner,
                                     uint16_t command,
                                     const uint8_t *payload,
                                     uint16_t length,
                                     uint8_t *out,
                                     uint16_t capacity,
                                     uint16_t *out_length) {
  if (out_length == NULL)
    return SPI_STATUS_INVALID_ARG;
  *out_length = 0;
  if (!quartermaster_owner_valid(owner) || payload == NULL || length < QM_HOST_PAYLOAD_BYTES ||
      out == NULL || capacity < QM_HOST_REPLY_BYTES)
    return SPI_STATUS_INVALID_ARG;
  bool explicit_control =
      command == SPI_ID_HOST_QUARTERMASTER_CONTROL && (payload[0] == 13 || payload[0] == 14);
  if (explicit_control && (length != 2 || payload[1] > 1))
    return SPI_STATUS_INVALID_ARG;
  bool node_control = command == SPI_ID_HOST_QUARTERMASTER_CONTROL && payload[0] == 12;
  if (node_control && (length != 3 || payload[1] > QM_NODE_PAIR ||
                       (payload[1] == QM_NODE_START && payload[2] >= QM_NODE_KIND_COUNT) ||
                       (payload[1] == QM_NODE_PAIR && payload[2] >= QM_NODE_CORES) ||
                       (payload[1] == QM_NODE_STOP && payload[2])))
    return SPI_STATUS_INVALID_ARG;
  bool theme_control = command == SPI_ID_HOST_QUARTERMASTER_CONTROL && payload[0] == 11;
  if (theme_control && (length != 2 || payload[1] >= QM_THEME_COUNT))
    return SPI_STATUS_INVALID_ARG;
  bool radio_control =
      command == SPI_ID_HOST_QUARTERMASTER_CONTROL && (payload[0] == 9 || payload[0] == 10);
  if (radio_control && length != (payload[0] == 9 ? 2 : 1))
    return SPI_STATUS_INVALID_ARG;
  bool key_write = command == SPI_ID_HOST_QUARTERMASTER_CONTROL && payload[0] == QM_HOST_KEY_SET;
  bool upload_control =
      command == SPI_ID_HOST_QUARTERMASTER_CONTROL && payload[0] >= 6 && payload[0] <= 8;
  if (upload_control && length != (payload[0] == 6 ? 5 : payload[0] == 7 ? 6 : 1))
    return SPI_STATUS_INVALID_ARG;
  if (key_write) {
    if (length < QM_HOST_KEY_HEADER || length > QM_HOST_KEY_HEADER + QM_KEY_MAX_BYTES ||
        !qm_credentials_valid((qm_credential_t)payload[1],
                              (const char *)payload + QM_HOST_KEY_HEADER,
                              length - QM_HOST_KEY_HEADER))
      return SPI_STATUS_INVALID_ARG;
  } else if (!upload_control && !radio_control && !theme_control && !node_control &&
             !explicit_control && length != QM_HOST_PAYLOAD_BYTES)
    return SPI_STATUS_INVALID_ARG;
  uint8_t page = QM_HOST_SUMMARY;
  if (command == SPI_ID_HOST_QUARTERMASTER_CONTROL) {
    esp_err_t error = ESP_ERR_INVALID_ARG;
    if (explicit_control) {
      quartermaster_control_t action =
          payload[0] == 13 ? (payload[1] ? QUARTERMASTER_PAUSE_ON : QUARTERMASTER_PAUSE_OFF)
                           : (payload[1] ? QUARTERMASTER_QUIET_ON : QUARTERMASTER_QUIET_OFF);
      error = quartermaster_service_control(owner, action);
    } else if (node_control) {
      error = quartermaster_node_control(owner, payload[1], payload[2]);
      page = QM_HOST_NODE_PAGE;
    } else if (theme_control) {
      error = quartermaster_preferences_set_theme(payload[1]);
      page = QM_HOST_THEME_PAGE;
    } else if (radio_control) {
      if (payload[0] == 10) {
        quartermaster_radio_cancel(owner);
        error = ESP_OK;
      } else
        error = quartermaster_radio_control(owner, (quartermaster_radio_control_t)payload[1]);
      page = payload[0] == 9 && payload[1] >= QUARTERMASTER_SDR_START ? QM_HOST_SDR_PAGE
                                                                      : QM_HOST_LORA_PAGE;
    } else if (upload_control) {
      page = QM_HOST_UPLOAD_PAGE;
      error = payload[0] == 6 ? quartermaster_upload_list(owner, read_u32(payload + 1))
              : payload[0] == 7
                  ? quartermaster_upload_start(owner, read_u32(payload + 2), (qm_site_t)payload[1])
                  : quartermaster_upload_cancel(owner);
    } else if (key_write) {
      error = quartermaster_preferences_set((qm_credential_t)payload[1],
                                            (const char *)payload + QM_HOST_KEY_HEADER,
                                            length - QM_HOST_KEY_HEADER);
      page = QM_HOST_KEYS_PAGE;
    } else if (payload[0] == QM_HOST_START)
      error = quartermaster_service_start(owner);
    else if (payload[0] >= QM_HOST_STOP && payload[0] <= QM_HOST_BAUD)
      error = quartermaster_service_control(owner,
                                            (quartermaster_control_t)(payload[0] - QM_HOST_STOP));
    if (error != ESP_OK)
      return error == ESP_ERR_NOT_SUPPORTED   ? SPI_STATUS_UNSUPPORTED
             : error == ESP_ERR_INVALID_STATE ? SPI_STATUS_BUSY
             : error == ESP_ERR_INVALID_ARG   ? SPI_STATUS_INVALID_ARG
                                              : SPI_STATUS_ERROR;
  } else if (command == SPI_ID_HOST_QUARTERMASTER_STATUS) {
    page = payload[0];
    if (page >= QM_HOST_PAGE_COUNT)
      return SPI_STATUS_INVALID_ARG;
  } else
    return SPI_STATUS_UNSUPPORTED;
  if (owner == QUARTERMASTER_OWNER_COMPANION) {
    quartermaster_radio_keepalive();
    quartermaster_node_keepalive();
    quartermaster_service_keepalive();
    quartermaster_upload_keepalive();
  }
  qm_snapshot_t *view = heap_caps_malloc(sizeof(*view), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  cJSON *json = cJSON_CreateObject();
  if (view == NULL || json == NULL) {
    free(view);
    cJSON_Delete(json);
    ESP_LOGE(TAG, "Snapshot allocation failed");
    return SPI_STATUS_ERROR;
  }
  quartermaster_service_snapshot(view);
  bool ok = true;
  if (page == QM_HOST_NODE_PAGE) {
    ok = node_json(json);
  } else if (page == QM_HOST_THEME_PAGE) {
    unsigned theme = quartermaster_preferences_theme();
    ok = cJSON_AddNumberToObject(json, "version", 1) &&
         cJSON_AddNumberToObject(json, "theme", theme) &&
         cJSON_AddStringToObject(json, "name", qm_theme_name(theme));
  } else if (page >= QM_HOST_LORA_PAGE) {
    ok = radio_json(json, view, page);
  } else if (page == QM_HOST_UPLOAD_PAGE) {
    ok = upload_json(json);
  } else if (page == QM_HOST_KEYS_PAGE) {
    qm_credentials_status_t status;
    if (quartermaster_preferences_status(&status) != ESP_OK) {
      free(view);
      cJSON_Delete(json);
      return SPI_STATUS_ERROR;
    }
    ok = cJSON_AddNumberToObject(json, "version", 1) != NULL &&
         cJSON_AddNumberToObject(json, "present", status.present) != NULL &&
         cJSON_AddNumberToObject(json, "available", status.available) != NULL &&
         cJSON_AddNumberToObject(json, "sites", qm_credentials_sites(status.present)) != NULL &&
         cJSON_AddBoolToObject(json, "upload_supported", true) != NULL;
  } else if (page == QM_HOST_SUMMARY)
    ok = summary(json, view);
  else if (page < QM_HOST_RECENT_FIRST) {
    size_t index = page - QM_HOST_ALERT_FIRST;
    if (index < view->alerts_count) {
      const qm_alert_t *alert = &view->alerts[index];
      ok = observation_json(json, &alert->observation);
      ok = (cJSON_AddNumberToObject(json, "id", alert->id) != NULL) && ok;
      ok = (cJSON_AddStringToObject(json, "category", qm_category_label(alert->match.category)) !=
            NULL) &&
           ok;
      ok = (cJSON_AddStringToObject(json, "reason", alert->match.reason) != NULL) && ok;
      ok = (cJSON_AddNumberToObject(json, "confidence", alert->match.confidence) != NULL) && ok;
      ok = (cJSON_AddNumberToObject(json, "located", alert->located) != NULL) && ok;
      if (alert->located) {
        ok = (cJSON_AddNumberToObject(json, "latitude", alert->fix.latitude) != NULL) && ok;
        ok = (cJSON_AddNumberToObject(json, "longitude", alert->fix.longitude) != NULL) && ok;
      }
    }
  } else {
    size_t index = page - QM_HOST_RECENT_FIRST;
    if (index < view->recent_count)
      ok = observation_json(json, &view->recent[index]);
  }
  bool printed = ok && cJSON_PrintPreallocated(json, (char *)out, capacity, false);
  if (printed)
    *out_length = (uint16_t)strlen((const char *)out);
  cJSON_Delete(json);
  free(view);
  return printed ? SPI_STATUS_OK : SPI_STATUS_ERROR;
}

uint8_t host_quartermaster_handle(uint16_t command,
                                  const uint8_t *payload,
                                  uint16_t length,
                                  uint8_t *out,
                                  uint16_t capacity,
                                  uint16_t *out_length) {
  return quartermaster_command_handle(
      QUARTERMASTER_OWNER_COMPANION, command, payload, length, out, capacity, out_length);
}
