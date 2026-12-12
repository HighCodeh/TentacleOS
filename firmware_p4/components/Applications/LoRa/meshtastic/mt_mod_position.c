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

#include "mt_mod_position.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"

#include "meshtastic_mesh.h"
#include "meshtastic_nvs.h"
#include "meshtastic_roles.h"

static const char *TAG = "MT_MOD_POSITION";

#define MT_POSITION_LATITUDE_LIMIT  900000000
#define MT_POSITION_LONGITUDE_LIMIT 1800000000
#define MT_POSITION_NVS_KEY         "fix_pos"
#define MT_POSITION_HOP_LIMIT       3
#define MT_POSITION_BCAST_ADDR      0xFFFFFFFF

static mt_mod_position_snapshot_t s_position;
static bool s_is_ready;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_flag s_writer = ATOMIC_FLAG_INIT;
static uint32_t s_last_broadcast_s;

static bool valid_coordinates(int32_t latitude, int32_t longitude) {
  return latitude >= -MT_POSITION_LATITUDE_LIMIT && latitude <= MT_POSITION_LATITUDE_LIMIT &&
         longitude >= -MT_POSITION_LONGITUDE_LIMIT && longitude <= MT_POSITION_LONGITUDE_LIMIT;
}

esp_err_t mt_mod_position_snapshot(mt_mod_position_snapshot_t *out_position) {
  if (out_position == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool is_ready = s_is_ready;
  *out_position = s_position;
  portEXIT_CRITICAL(&s_lock);
  return is_ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static uint16_t enc_varint(uint8_t *buf, uint64_t value) {
  uint16_t pos = 0;
  do {
    uint8_t byte = value & 0x7F;
    value >>= 7;
    if (value)
      byte |= 0x80;
    buf[pos++] = byte;
  } while (value);
  return pos;
}

static uint16_t enc_field_varint(uint8_t *buf, uint8_t field_num, int64_t value) {
  buf[0] = (field_num << 3) | 0;
  return 1 + enc_varint(&buf[1], (uint64_t)value);
}

static uint16_t enc_field_fixed32(uint8_t *buf, uint8_t field_num, uint32_t value) {
  buf[0] = (field_num << 3) | 5;
  memcpy(&buf[1], &value, 4);
  return 5;
}

static uint16_t build_position(uint8_t *out, const mt_mod_position_snapshot_t *position) {
  uint16_t pos = 0;
  pos += enc_field_fixed32(&out[pos], 1, (uint32_t)position->latitude_e7);
  pos += enc_field_fixed32(&out[pos], 2, (uint32_t)position->longitude_e7);
  pos += enc_field_varint(&out[pos], 3, position->altitude_m);
  return pos;
}

void mt_mod_position_init(uint32_t node_num) {
  (void)node_num;
  if (atomic_flag_test_and_set(&s_writer)) {
    ESP_LOGW(TAG, "Position initialization busy");
    return;
  }
  int32_t stored[3] = {0};
  int read_length = mt_nvs_get_blob(MT_POSITION_NVS_KEY, stored, sizeof(stored));
  bool is_enabled = read_length == sizeof(stored) && valid_coordinates(stored[0], stored[1]);
  bool is_ready = read_length == 0 || is_enabled;
  portENTER_CRITICAL(&s_lock);
  s_position = (mt_mod_position_snapshot_t){0};
  if (is_enabled)
    s_position = (mt_mod_position_snapshot_t){true, stored[0], stored[1], stored[2]};
  s_is_ready = is_ready;
  s_last_broadcast_s = 0;
  portEXIT_CRITICAL(&s_lock);
  atomic_flag_clear(&s_writer);
  if (!is_ready)
    ESP_LOGW(TAG, "Cannot load fixed position");
}

void mt_mod_position_on_received(const mt_packet_meta_t *meta,
                                 const uint8_t *payload,
                                 uint16_t len) {
  (void)payload;
  ESP_LOGI(TAG, "Position received from 0x%08lX (%u bytes)", (unsigned long)meta->from, len);

  mt_mod_position_snapshot_t position;
  if (!meta->want_response || mt_mod_position_snapshot(&position) != ESP_OK || !position.is_enabled)
    return;
  if (!mt_role_should_respond(mt_role_current()))
    return;

  uint8_t pos[48];
  uint16_t plen = build_position(pos, &position);
  meshtastic_mesh_send_data(meta->from,
                            meta->channel,
                            MT_POSITION_HOP_LIMIT,
                            MT_PORT_POSITION,
                            pos,
                            plen,
                            meta->id,
                            false,
                            false);
}

void mt_mod_position_tick(uint32_t now_s) {
  mt_mod_position_snapshot_t position;
  if (mt_mod_position_snapshot(&position) != ESP_OK || !position.is_enabled)
    return;
  uint32_t interval = mt_role_position_interval_secs(mt_role_current());
  if (interval == 0)
    return;
  portENTER_CRITICAL(&s_lock);
  bool is_due = now_s - s_last_broadcast_s >= interval;
  if (is_due)
    s_last_broadcast_s = now_s;
  portEXIT_CRITICAL(&s_lock);
  if (!is_due)
    return;

  uint8_t pos[48];
  uint16_t plen = build_position(pos, &position);
  ESP_LOGI(TAG,
           "Broadcast Position - lat=%.6f lon=%.6f",
           position.latitude_e7 / 1.0e7,
           position.longitude_e7 / 1.0e7);
  meshtastic_mesh_send_data(MT_POSITION_BCAST_ADDR,
                            0,
                            MT_POSITION_HOP_LIMIT,
                            MT_PORT_POSITION,
                            pos,
                            plen,
                            0,
                            false,
                            false);
}

static esp_err_t save_position(const mt_mod_position_snapshot_t *candidate) {
  if (atomic_flag_test_and_set(&s_writer))
    return ESP_ERR_INVALID_STATE;
  mt_mod_position_snapshot_t current;
  esp_err_t error = mt_mod_position_snapshot(&current);
  if (error != ESP_OK)
    goto cleanup;
  if (candidate->is_enabled) {
    int32_t stored[3] = {candidate->latitude_e7, candidate->longitude_e7, candidate->altitude_m};
    error = mt_nvs_set_blob(MT_POSITION_NVS_KEY, stored, sizeof(stored));
  } else {
    error = mt_nvs_erase(MT_POSITION_NVS_KEY);
    if (error == ESP_ERR_NVS_NOT_FOUND)
      error = ESP_OK;
    if (error == ESP_OK)
      error = mt_nvs_commit();
  }
  if (error != ESP_OK)
    goto cleanup;
  portENTER_CRITICAL(&s_lock);
  s_position = *candidate;
  s_last_broadcast_s = 0;
  portEXIT_CRITICAL(&s_lock);
cleanup:
  atomic_flag_clear(&s_writer);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Position save failed: %s", esp_err_to_name(error));
  else
    ESP_LOGI(TAG, "Fixed position %s", candidate->is_enabled ? "saved" : "removed");
  return error;
}

esp_err_t mt_mod_position_set_fixed(int32_t lat_e7, int32_t lon_e7, int32_t alt_m) {
  if (!valid_coordinates(lat_e7, lon_e7))
    return ESP_ERR_INVALID_ARG;
  mt_mod_position_snapshot_t candidate = {true, lat_e7, lon_e7, alt_m};
  return save_position(&candidate);
}

esp_err_t mt_mod_position_remove_fixed(void) {
  mt_mod_position_snapshot_t candidate = {0};
  return save_position(&candidate);
}
