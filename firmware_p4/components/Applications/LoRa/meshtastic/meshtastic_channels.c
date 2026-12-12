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

#include "meshtastic_channels.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"

#include "firmware_crypto.h"
#include "meshtastic_nvs.h"

#define MT_CHANNELS_NVS_KEY     "channels"
#define MT_CHANNEL_DIGEST_BYTES 32U

typedef enum {
  CHANNEL_CONFIGURE,
  CHANNEL_DISABLE,
  CHANNEL_ID,
  CHANNEL_RENAME,
  CHANNEL_UPDATE_COUNT
} channel_update_kind_t;
typedef struct {
  channel_update_kind_t kind;
  uint8_t index;
  const char *name;
  const uint8_t *psk;
  mt_channel_role_t role;
  uint32_t id;
} channel_update_t;

static const char *TAG = "MESHTASTIC_CHANNELS";
static const uint8_t DEFAULT_PSK[MT_PSK_SIZE] = {
    0xd4,
    0xf1,
    0xbb,
    0x3a,
    0x20,
    0x29,
    0x07,
    0x59,
    0xf0,
    0xbc,
    0xff,
    0xab,
    0xcf,
    0x4e,
    0x69,
    0x01,
};

static mt_channel_t s_channels[MT_MAX_CHANNELS];
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_flag s_writer = ATOMIC_FLAG_INIT;
static bool s_is_ready;

static esp_err_t update(const channel_update_t *request);
static esp_err_t compute_hash(const uint8_t *psk, uint8_t *out_hash);

esp_err_t mt_channels_init(void) {
  if (atomic_flag_test_and_set(&s_writer))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = ESP_OK;
  mt_channel_t *candidate =
      heap_caps_calloc(1, sizeof(s_channels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Cannot allocate channel initialization buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  int length = mt_nvs_get_blob(MT_CHANNELS_NVS_KEY, candidate, sizeof(s_channels));
  if (length == 0) {
    candidate[0].is_used = true;
    candidate[0].role = MT_CH_PRIMARY;
    memcpy(candidate[0].psk, DEFAULT_PSK, MT_PSK_SIZE);
    strcpy(candidate[0].name, "LongFast");
    error = compute_hash(DEFAULT_PSK, &candidate[0].hash);
    if (error != ESP_OK)
      goto cleanup;
    error = mt_nvs_set_blob(MT_CHANNELS_NVS_KEY, candidate, sizeof(s_channels));
    if (error != ESP_OK)
      goto cleanup;
  } else if (length != (int)sizeof(s_channels)) {
    error = length < 0 ? ESP_FAIL : ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }
  for (size_t index = 0; index < MT_MAX_CHANNELS; ++index) {
    if ((unsigned)candidate[index].role >= MT_CH_COUNT ||
        memchr(candidate[index].name, '\0', sizeof(candidate[index].name)) == NULL) {
      error = ESP_ERR_INVALID_ARG;
      goto cleanup;
    }
  }
  portENTER_CRITICAL(&s_lock);
  memcpy(s_channels, candidate, sizeof(s_channels));
  s_is_ready = true;
  portEXIT_CRITICAL(&s_lock);
cleanup:
  free(candidate);
  atomic_flag_clear(&s_writer);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Channel initialization failed: %s", esp_err_to_name(error));
  return error;
}

esp_err_t mt_channel_snapshot(uint8_t index, mt_channel_t *out_channel) {
  if (index >= MT_MAX_CHANNELS || out_channel == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  bool is_ready = s_is_ready;
  if (is_ready)
    *out_channel = s_channels[index];
  portEXIT_CRITICAL(&s_lock);
  return is_ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t
mt_channel_set(uint8_t index, const char *name, const uint8_t *psk, mt_channel_role_t role) {
  channel_update_t request = {
      .kind = CHANNEL_CONFIGURE, .index = index, .name = name, .psk = psk, .role = role};
  return update(&request);
}

esp_err_t mt_channel_disable(uint8_t index) {
  channel_update_t request = {.kind = CHANNEL_DISABLE, .index = index};
  return update(&request);
}

esp_err_t mt_channel_rename(uint8_t index, const char *name) {
  if (name == NULL || name[0] == '\0')
    return ESP_ERR_INVALID_ARG;
  channel_update_t request = {.kind = CHANNEL_RENAME, .index = index, .name = name};
  return update(&request);
}

esp_err_t mt_channel_set_id(uint8_t index, uint32_t id) {
  channel_update_t request = {.kind = CHANNEL_ID, .index = index, .id = id};
  return update(&request);
}

bool mt_channel_lookup_by_hash(uint8_t hash, uint8_t *out_index, uint8_t *out_psk) {
  bool found = false;
  portENTER_CRITICAL(&s_lock);
  for (size_t index = 0; s_is_ready && index < MT_MAX_CHANNELS; ++index) {
    const mt_channel_t *channel = &s_channels[index];
    if (channel->is_used && channel->role != MT_CH_DISABLED && channel->hash == hash) {
      if (out_index != NULL)
        *out_index = (uint8_t)index;
      if (out_psk != NULL)
        memcpy(out_psk, channel->psk, MT_PSK_SIZE);
      found = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
  return found;
}

uint8_t mt_channel_primary_hash(void) {
  uint8_t hash = 0;
  portENTER_CRITICAL(&s_lock);
  for (size_t index = 0; s_is_ready && index < MT_MAX_CHANNELS; ++index) {
    if (s_channels[index].is_used && s_channels[index].role == MT_CH_PRIMARY) {
      hash = s_channels[index].hash;
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
  return hash;
}

void mt_channel_primary_psk(uint8_t *out_psk) {
  if (out_psk == NULL)
    return;
  memcpy(out_psk, DEFAULT_PSK, MT_PSK_SIZE);
  portENTER_CRITICAL(&s_lock);
  for (size_t index = 0; s_is_ready && index < MT_MAX_CHANNELS; ++index) {
    if (s_channels[index].is_used && s_channels[index].role == MT_CH_PRIMARY) {
      memcpy(out_psk, s_channels[index].psk, MT_PSK_SIZE);
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
}

static esp_err_t update(const channel_update_t *request) {
  if (request->index >= MT_MAX_CHANNELS ||
      (request->kind == CHANNEL_CONFIGURE && (unsigned)request->role >= MT_CH_COUNT) ||
      (request->name != NULL &&
       strnlen(request->name, sizeof(s_channels[0].name)) >= sizeof(s_channels[0].name)))
    return ESP_ERR_INVALID_ARG;
  if (atomic_flag_test_and_set(&s_writer))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = ESP_OK;
  mt_channel_t *candidate =
      heap_caps_calloc(1, sizeof(s_channels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Cannot allocate channel update buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  portENTER_CRITICAL(&s_lock);
  bool is_ready = s_is_ready;
  memcpy(candidate, s_channels, sizeof(s_channels));
  portEXIT_CRITICAL(&s_lock);
  if (!is_ready) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  mt_channel_t *channel = &candidate[request->index];
  if (request->kind == CHANNEL_ID) {
    channel->id = request->id;
  } else if (request->kind == CHANNEL_DISABLE) {
    channel->is_used = false;
    channel->role = MT_CH_DISABLED;
  } else if (request->kind == CHANNEL_RENAME) {
    strcpy(channel->name, request->name);
    if (!channel->is_used || channel->role == MT_CH_DISABLED) {
      esp_fill_random(channel->psk, MT_PSK_SIZE);
      error = compute_hash(channel->psk, &channel->hash);
      if (error != ESP_OK)
        goto cleanup;
      channel->is_used = true;
      channel->role = MT_CH_SECONDARY;
    }
  } else {
    channel->role = request->role;
    channel->is_used = request->role != MT_CH_DISABLED;
    if (request->name != NULL)
      strcpy(channel->name, request->name);
    if (request->psk != NULL) {
      memcpy(channel->psk, request->psk, MT_PSK_SIZE);
      error = compute_hash(channel->psk, &channel->hash);
      if (error != ESP_OK)
        goto cleanup;
    }
    if (request->role == MT_CH_PRIMARY) {
      for (size_t index = 0; index < MT_MAX_CHANNELS; ++index) {
        if (index != request->index && candidate[index].role == MT_CH_PRIMARY)
          candidate[index].role = MT_CH_SECONDARY;
      }
    }
  }
  error = mt_nvs_set_blob(MT_CHANNELS_NVS_KEY, candidate, sizeof(s_channels));
  if (error == ESP_OK) {
    portENTER_CRITICAL(&s_lock);
    memcpy(s_channels, candidate, sizeof(s_channels));
    portEXIT_CRITICAL(&s_lock);
  }
cleanup:
  free(candidate);
  atomic_flag_clear(&s_writer);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Channel update failed: %s", esp_err_to_name(error));
  else
    ESP_LOGI(TAG, "Channel %u saved", request->index);
  return error;
}

static esp_err_t compute_hash(const uint8_t *psk, uint8_t *out_hash) {
  uint8_t digest[MT_CHANNEL_DIGEST_BYTES];
  esp_err_t error = firmware_crypto_sha256((firmware_crypto_span_t){psk, MT_PSK_SIZE}, digest);
  if (error == ESP_OK)
    *out_hash = digest[0];
  return error;
}
