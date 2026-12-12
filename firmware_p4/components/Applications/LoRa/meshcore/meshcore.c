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

#include "meshcore_internal.h"

#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "meshcore_nvs.h"
#include "sx1262.h"
#include "sx1262_regs.h"

static const char *TAG = "MESHCORE";

#define MC_NVS_KEY_NAME       "node_name"
#define MC_NVS_KEY_LAT        "adv_lat"
#define MC_NVS_KEY_LON        "adv_lon"
#define MC_NVS_KEY_HAS_LATLON "has_latlon"
#define MC_NVS_KEY_POSITION   "adv_position"
#define MC_LATITUDE_LIMIT     90000000
#define MC_LONGITUDE_LIMIT    180000000
#define MC_POSITION_FIELDS    3U

#define MC_NVS_KEY_RADIO "radio"

static meshcore_identity_t s_identity;
static meshcore_callbacks_t s_cbs;
static bool s_is_running = false;

static int32_t s_adv_lat = 0;
static int32_t s_adv_lon = 0;
static bool s_has_latlon = false;
static bool s_is_position_ready;
static portMUX_TYPE s_position_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_flag s_position_writer = ATOMIC_FLAG_INIT;

static bool valid_position(int32_t lat, int32_t lon) {
  return lat >= -MC_LATITUDE_LIMIT && lat <= MC_LATITUDE_LIMIT && lon >= -MC_LONGITUDE_LIMIT &&
         lon <= MC_LONGITUDE_LIMIT;
}

static esp_err_t load_position(void) {
  if (atomic_flag_test_and_set(&s_position_writer))
    return ESP_ERR_INVALID_STATE;
  int32_t stored[MC_POSITION_FIELDS] = {0};
  size_t size = sizeof(stored);
  esp_err_t error = mc_nvs_get_blob(MC_NVS_KEY_POSITION, stored, &size);
  if (error == ESP_ERR_NVS_NOT_FOUND) {
    uint32_t enabled = 0, lat = 0, lon = 0;
    error = mc_nvs_get_u32(MC_NVS_KEY_HAS_LATLON, &enabled);
    if (error == ESP_ERR_NVS_NOT_FOUND)
      error = ESP_OK;
    if (error == ESP_OK && enabled != 0) {
      error = mc_nvs_get_u32(MC_NVS_KEY_LAT, &lat);
      if (error == ESP_OK)
        error = mc_nvs_get_u32(MC_NVS_KEY_LON, &lon);
    }
    stored[0] = enabled != 0;
    stored[1] = (int32_t)lat;
    stored[2] = (int32_t)lon;
  } else if (error == ESP_OK && size != sizeof(stored)) {
    error = ESP_ERR_INVALID_SIZE;
  }
  if (error == ESP_OK &&
      ((stored[0] != 0 && stored[0] != 1) || !valid_position(stored[1], stored[2])))
    error = ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_position_lock);
  s_is_position_ready = error == ESP_OK;
  s_has_latlon = s_is_position_ready && stored[0] != 0;
  s_adv_lat = s_has_latlon ? stored[1] : 0;
  s_adv_lon = s_has_latlon ? stored[2] : 0;
  portEXIT_CRITICAL(&s_position_lock);
  atomic_flag_clear(&s_position_writer);
  return error;
}

static meshcore_radio_prefs_t s_radio_prefs;

static uint32_t s_time_base_unix = 0;
static uint32_t s_time_base_tick_ms = 0;

esp_err_t meshcore_init(const meshcore_identity_t *identity, const meshcore_callbacks_t *cbs) {
  if (identity == NULL)
    return ESP_ERR_INVALID_ARG;

  esp_err_t nvs_error = mc_nvs_init();
  if (nvs_error != ESP_OK)
    return nvs_error;

  memcpy(&s_identity, identity, sizeof(*identity));

  char name_nvs[MESHCORE_NAME_MAX] = {0};
  if (mc_nvs_get_str(MC_NVS_KEY_NAME, name_nvs, sizeof(name_nvs)) == ESP_OK && name_nvs[0] != 0) {
    strncpy(s_identity.name, name_nvs, MESHCORE_NAME_MAX - 1);
    s_identity.name[MESHCORE_NAME_MAX - 1] = 0;
  }

  esp_err_t position_error = load_position();
  if (position_error != ESP_OK)
    return position_error;

  esp_err_t radio_error = meshcore_load_radio_prefs(&s_radio_prefs);
  if (radio_error != ESP_OK)
    return radio_error;

  if (cbs == NULL) {
    memset(&s_cbs, 0, sizeof(s_cbs));
  } else {
    s_cbs = *cbs;
  }

  esp_err_t db_error = mc_db_init();
  if (db_error != ESP_OK)
    return db_error;
  mc_router_init();

  ESP_LOGI(TAG,
           "Init: node='%s' adv_type=%u (latlon=%d %d %s)",
           s_identity.name,
           s_identity.adv_type,
           (int)s_adv_lat,
           (int)s_adv_lon,
           s_has_latlon ? "yes" : "no");
  return ESP_OK;
}

esp_err_t meshcore_start(void) {
  if (s_is_running)
    return ESP_ERR_INVALID_STATE;

  esp_err_t ret = sx1262_receive_continuous();
  if (ret != ESP_OK)
    return ret;

  s_is_running = true;
  ESP_LOGI(TAG, "Started -- RX continuous");
  return ESP_OK;
}

void meshcore_stop(void) {
  if (!s_is_running)
    return;
  sx1262_stop_rx();
  s_is_running = false;
}

void meshcore_poll(void) {
  if (s_is_running)
    mc_router_rx_process();
  mc_pendings_gc();
  mc_router_relay_process();
}

void meshcore_set_node_name(const char *name) {
  if (name == NULL)
    return;
  strncpy(s_identity.name, name, MESHCORE_NAME_MAX - 1);
  s_identity.name[MESHCORE_NAME_MAX - 1] = 0;
  mc_nvs_set_str(MC_NVS_KEY_NAME, s_identity.name);
  ESP_LOGI(TAG, "Node name set to '%s'", s_identity.name);
  meshcore_send_advert_throttled();
}

esp_err_t meshcore_set_advert_latlon(int32_t lat_e6, int32_t lon_e6, bool has_latlon) {
  if (has_latlon && !valid_position(lat_e6, lon_e6))
    return ESP_ERR_INVALID_ARG;
  if (atomic_flag_test_and_set(&s_position_writer))
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_position_lock);
  bool is_ready = s_is_position_ready;
  portEXIT_CRITICAL(&s_position_lock);
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (!is_ready)
    goto cleanup;
  int32_t stored[MC_POSITION_FIELDS] = {
      has_latlon, has_latlon ? lat_e6 : 0, has_latlon ? lon_e6 : 0};
  error = mc_nvs_set_blob(MC_NVS_KEY_POSITION, stored, sizeof(stored));
  if (error != ESP_OK)
    goto cleanup;
  portENTER_CRITICAL(&s_position_lock);
  s_adv_lat = stored[1];
  s_adv_lon = stored[2];
  s_has_latlon = has_latlon;
  portEXIT_CRITICAL(&s_position_lock);
cleanup:
  atomic_flag_clear(&s_position_writer);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Position save failed: %s", esp_err_to_name(error));
    return error;
  }
  ESP_LOGI(TAG, "Advert position saved (%s)", has_latlon ? "on" : "off");
  meshcore_send_advert_throttled();
  return ESP_OK;
}

void meshcore_get_pub_key(uint8_t out[32]) {
  if (out != NULL)
    memcpy(out, s_identity.pub_key, 32);
}

void meshcore_get_name(char *out, size_t max) {
  if (out == NULL || max == 0)
    return;
  strncpy(out, s_identity.name, max - 1);
  out[max - 1] = 0;
}

void meshcore_get_advert_latlon(int32_t *out_lat_e6, int32_t *out_lon_e6, bool *out_has) {
  portENTER_CRITICAL(&s_position_lock);
  if (out_lat_e6 != NULL)
    *out_lat_e6 = s_adv_lat;
  if (out_lon_e6 != NULL)
    *out_lon_e6 = s_adv_lon;
  if (out_has != NULL)
    *out_has = s_has_latlon;
  portEXIT_CRITICAL(&s_position_lock);
}

uint8_t meshcore_get_adv_type(void) {
  return s_identity.adv_type;
}

void meshcore_set_unix_time(uint32_t ts) {
  s_time_base_unix = ts;
  s_time_base_tick_ms = mc_now_ms();
  ESP_LOGI(TAG, "Unix time synced: %lu", (unsigned long)ts);
}

uint32_t meshcore_get_unix_time(void) {
  if (s_time_base_unix == 0) {
    return MC_FALLBACK_EPOCH + (mc_now_ms() / 1000);
  }
  return s_time_base_unix + ((mc_now_ms() - s_time_base_tick_ms) / 1000);
}

static esp_err_t build_radio_config(const meshcore_radio_prefs_t *prefs, sx1262_config_t *out) {
  if (prefs == NULL || out == NULL)
    return ESP_ERR_INVALID_ARG;
  uint32_t freq_hz = prefs->freq_hz, bw_hz = prefs->bw_hz;
  uint8_t sf = prefs->sf, cr = prefs->cr;
  int8_t tx_power_dbm = prefs->tx_power_dbm;
  if (freq_hz < 150000000UL || freq_hz > 960000000UL)
    return ESP_ERR_INVALID_ARG;
  if (sf < 5 || sf > 12)
    return ESP_ERR_INVALID_ARG;
  if (cr < 5 || cr > 8)
    return ESP_ERR_INVALID_ARG;
  if (tx_power_dbm < -9 || tx_power_dbm > 22)
    return ESP_ERR_INVALID_ARG;

  static const struct {
    uint32_t hz;
    uint8_t code;
  } BW_TABLE[] = {
      {7810, SX1262_LORA_BW_7},
      {10420, SX1262_LORA_BW_10},
      {15630, SX1262_LORA_BW_15},
      {20830, SX1262_LORA_BW_20},
      {31250, SX1262_LORA_BW_31},
      {41670, SX1262_LORA_BW_41},
      {62500, SX1262_LORA_BW_62},
      {125000, SX1262_LORA_BW_125},
      {250000, SX1262_LORA_BW_250},
      {500000, SX1262_LORA_BW_500},
  };
#define BW_TABLE_COUNT (sizeof(BW_TABLE) / sizeof(BW_TABLE[0]))

  uint8_t bw_code = 0xFF;
  uint32_t best_diff = UINT32_MAX;
  for (size_t i = 0; i < BW_TABLE_COUNT; i++) {
    uint32_t d = (bw_hz > BW_TABLE[i].hz) ? (bw_hz - BW_TABLE[i].hz) : (BW_TABLE[i].hz - bw_hz);
    if (d < best_diff) {
      best_diff = d;
      bw_code = BW_TABLE[i].code;
    }
  }
  if ((uint64_t)best_diff * 10 > bw_hz)
    return ESP_ERR_INVALID_ARG;

  out->frequency_hz = freq_hz;
  out->sf = sf;
  out->bw = bw_code;
  out->cr = cr - 4;
  out->tx_power_dbm = tx_power_dbm;
  out->preamble_len = sf <= MESHCORE_FAST_SF_MAX ? MESHCORE_FAST_PREAMBLE : MESHCORE_SLOW_PREAMBLE;
  out->is_crc_on = true;
  out->is_inverted_iq = false;
  out->is_implicit_hdr = false;
  out->is_public_network = false;
  out->sync_word = 0;
  out->is_rx_boosted = true;
  return ESP_OK;
}

esp_err_t meshcore_load_radio_prefs(meshcore_radio_prefs_t *out) {
  if (out == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = mc_nvs_init();
  if (err != ESP_OK)
    return err;
  meshcore_radio_prefs_t prefs = {.freq_hz = MESHCORE_FREQ_HZ,
                                  .bw_hz = MESHCORE_BW_HZ,
                                  .sf = MESHCORE_SF,
                                  .cr = MESHCORE_CR,
                                  .tx_power_dbm = MESHCORE_TX_POWER_DBM};
  meshcore_radio_prefs_t stored = {0};
  size_t len = sizeof(stored);
  err = mc_nvs_get_blob(MC_NVS_KEY_RADIO, &stored, &len);
  if (err == ESP_OK) {
    if (len != sizeof(stored))
      return ESP_ERR_INVALID_SIZE;
    prefs = stored;
  } else if (err != ESP_ERR_NVS_NOT_FOUND) {
    return err;
  }
  sx1262_config_t config = {0};
  err = build_radio_config(&prefs, &config);
  if (err == ESP_OK)
    *out = prefs;
  return err;
}

esp_err_t meshcore_load_radio_config(sx1262_config_t *out) {
  if (out == NULL)
    return ESP_ERR_INVALID_ARG;
  meshcore_radio_prefs_t prefs;
  esp_err_t err = meshcore_load_radio_prefs(&prefs);
  return err == ESP_OK ? build_radio_config(&prefs, out) : err;
}

esp_err_t meshcore_save_radio_prefs(const meshcore_radio_prefs_t *prefs) {
  sx1262_config_t config = {0};
  esp_err_t err = build_radio_config(prefs, &config);
  if (err == ESP_OK)
    err = mc_nvs_set_blob(MC_NVS_KEY_RADIO, prefs, sizeof(*prefs));
  return err;
}

esp_err_t meshcore_set_radio_params(
    uint32_t freq_hz, uint32_t bw_hz, uint8_t sf, uint8_t cr, int8_t tx_power_dbm) {
  meshcore_radio_prefs_t prefs = {
      .freq_hz = freq_hz, .bw_hz = bw_hz, .sf = sf, .cr = cr, .tx_power_dbm = tx_power_dbm};
  sx1262_config_t cfg = {0}, previous = {0};
  esp_err_t ret = build_radio_config(&prefs, &cfg);
  if (ret != ESP_OK)
    return ret;
  ret = build_radio_config(&s_radio_prefs, &previous);
  if (ret != ESP_OK)
    return ret;
  sx1262_stop_rx();
  ret = sx1262_config_lora(&cfg);
  if (ret == ESP_OK && s_is_running)
    ret = sx1262_receive_continuous();
  if (ret == ESP_OK)
    ret = meshcore_save_radio_prefs(&prefs);
  if (ret != ESP_OK) {
    sx1262_stop_rx();
    esp_err_t restore = sx1262_config_lora(&previous);
    if (restore == ESP_OK && s_is_running)
      restore = sx1262_receive_continuous();
    if (restore != ESP_OK) {
      s_is_running = false;
      ESP_LOGE(TAG, "Radio restore failed: %s", esp_err_to_name(restore));
    }
    ESP_LOGE(TAG, "Radio reconfig/save failed: %s", esp_err_to_name(ret));
    return ret;
  }
  s_radio_prefs = prefs;
  ESP_LOGI(TAG,
           "Radio applied and saved: %luHz BW%lu SF%u CR4/%u TX%ddBm RX boosted",
           (unsigned long)freq_hz,
           (unsigned long)bw_hz,
           sf,
           cr,
           tx_power_dbm);
  return ESP_OK;
}

const meshcore_radio_prefs_t *meshcore_get_radio_prefs(void) {
  return &s_radio_prefs;
}

const meshcore_identity_t *mc_get_identity(void) {
  return &s_identity;
}

const meshcore_callbacks_t *mc_get_callbacks(void) {
  return &s_cbs;
}

bool mc_is_running(void) {
  return s_is_running;
}

void mc_get_advert_latlon_internal(int32_t *out_lat, int32_t *out_lon, bool *out_has) {
  meshcore_get_advert_latlon(out_lat, out_lon, out_has);
}

uint32_t mc_now_ms(void) {
  return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}
