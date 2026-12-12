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

#include "esp_attr.h"

#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"

#include "meshcore_nvs.h"
#include "lora_session.h"

static const char *TAG = "MC_DB";

#define MC_NVS_KEY_CHANNELS "channels"
#define MC_NVS_KEY_CONTACTS "contacts"
#define MC_PATH_HASH_SHIFT  6
#define MC_PATH_COUNT_MASK  0x3f

static const uint8_t MC_PUBLIC_CHANNEL_SECRET[16] = {
    0x8b,
    0x33,
    0x87,
    0xe9,
    0xc5,
    0xcd,
    0xea,
    0x6a,
    0xc9,
    0xe5,
    0xed,
    0xba,
    0xa1,
    0x15,
    0xcd,
    0x72,
};

typedef struct {
  bool is_valid;
  uint8_t hash[8];
  uint32_t timestamp_ms;
} mc_dedup_entry_t;

typedef struct {
  bool is_used;
  uint32_t expected_crc;
  uint8_t peer_pub[32];
  uint32_t deadline_ms;
} mc_pending_t;

static meshcore_channel_t s_channels[MESHCORE_MAX_CHANNELS];
static portMUX_TYPE s_channel_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_flag s_channel_writer = ATOMIC_FLAG_INIT;
static bool s_channels_ready;
EXT_RAM_BSS_ATTR static meshcore_contact_t s_contacts[MESHCORE_MAX_CONTACTS];

EXT_RAM_BSS_ATTR static mc_dedup_entry_t s_dedup[MC_DEDUP_SIZE];
static uint16_t s_dedup_idx = 0;

static mc_pending_t s_pendings[MC_PENDINGS_SIZE];

static esp_err_t init_db(void);
static size_t count_contacts(void);
static bool upsert_contact(const meshcore_contact_t *src);
static bool remove_contact(const uint8_t pub_key[32]);
static bool reset_path(const uint8_t pub_key[32]);
static bool channel_compute_hash(meshcore_channel_t *ch);
static esp_err_t channels_load_or_default(void);
static esp_err_t
channel_update(uint8_t index, const char *name, const uint8_t *secret, bool is_rename);
static void contacts_load(void);
static meshcore_contact_t *contact_alloc_slot(const uint8_t pub_key[32]);

esp_err_t meshcore_channel_snapshot(uint8_t index, meshcore_channel_t *out_channel) {
  if (index >= MESHCORE_MAX_CHANNELS || out_channel == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_channel_lock);
  bool is_ready = s_channels_ready;
  if (is_ready)
    *out_channel = s_channels[index];
  portEXIT_CRITICAL(&s_channel_lock);
  return is_ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t meshcore_channel_save(uint8_t index, const char *name, const uint8_t *secret) {
  return channel_update(index, name, secret, false);
}

bool meshcore_channel_set(uint8_t index, const char *name, const uint8_t secret[16]) {
  return meshcore_channel_save(index, name, secret) == ESP_OK;
}

esp_err_t meshcore_channel_rename(uint8_t index, const char *name) {
  if (name == NULL || name[0] == '\0')
    return ESP_ERR_INVALID_ARG;
  return channel_update(index, name, NULL, true);
}

const meshcore_contact_t *meshcore_contacts_array(void) {
  return s_contacts;
}

const meshcore_contact_t *meshcore_contact_find(const uint8_t pub_key[32]) {
  return mc_contact_find_mut(pub_key);
}

const meshcore_contact_t *meshcore_contact_find_by_hash(uint8_t hash_byte) {
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used && s_contacts[i].pub_key[0] == hash_byte) {
      return &s_contacts[i];
    }
  }
  return NULL;
}

meshcore_contact_t *mc_contact_find_mut(const uint8_t pub_key[32]) {
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used && memcmp(s_contacts[i].pub_key, pub_key, 32) == 0) {
      return &s_contacts[i];
    }
  }
  return NULL;
}

void mc_contacts_persist(void) {
  mc_nvs_set_blob(MC_NVS_KEY_CONTACTS, s_contacts, sizeof(s_contacts));
}

bool mc_dedup_check_add(const uint8_t hash[8]) {
  uint32_t t = mc_now_ms();
  for (int i = 0; i < MC_DEDUP_SIZE; i++) {
    if (s_dedup[i].is_valid && memcmp(s_dedup[i].hash, hash, 8) == 0 &&
        (t - s_dedup[i].timestamp_ms) < MC_DEDUP_TTL_MS) {
      return true;
    }
  }
  memcpy(s_dedup[s_dedup_idx].hash, hash, 8);
  s_dedup[s_dedup_idx].timestamp_ms = t;
  s_dedup[s_dedup_idx].is_valid = true;
  s_dedup_idx = (s_dedup_idx + 1) % MC_DEDUP_SIZE;
  return false;
}

void mc_pendings_gc(void) {
  uint32_t t = mc_now_ms();
  for (int i = 0; i < MC_PENDINGS_SIZE; i++) {
    if (s_pendings[i].is_used && (int32_t)(t - s_pendings[i].deadline_ms) >= 0) {
      ESP_LOGW(TAG,
               "ACK pending #%d expired (CRC=0x%08lX)",
               i,
               (unsigned long)s_pendings[i].expected_crc);
      s_pendings[i].is_used = false;
    }
  }
}

void mc_pendings_add(uint32_t crc, const uint8_t peer_pub[32]) {
  mc_pendings_gc();
  for (int i = 0; i < MC_PENDINGS_SIZE; i++) {
    if (!s_pendings[i].is_used) {
      s_pendings[i].is_used = true;
      s_pendings[i].expected_crc = crc;
      memcpy(s_pendings[i].peer_pub, peer_pub, 32);
      s_pendings[i].deadline_ms = mc_now_ms() + MC_PENDING_TTL_MS;
      return;
    }
  }
  ESP_LOGW(TAG, "Pendings full -- replacing slot 0");
  s_pendings[0].expected_crc = crc;
  memcpy(s_pendings[0].peer_pub, peer_pub, 32);
  s_pendings[0].deadline_ms = mc_now_ms() + MC_PENDING_TTL_MS;
}

bool mc_pendings_match(uint32_t crc, uint8_t out_peer[32]) {
  mc_pendings_gc();
  for (int i = 0; i < MC_PENDINGS_SIZE; i++) {
    if (s_pendings[i].is_used && s_pendings[i].expected_crc == crc) {
      memcpy(out_peer, s_pendings[i].peer_pub, 32);
      s_pendings[i].is_used = false;
      return true;
    }
  }
  return false;
}

esp_err_t mc_db_init(void) {
  esp_err_t error = lora_session_nodes_acquire();
  if (error != ESP_OK)
    return error;
  error = init_db();
  lora_session_nodes_release();
  return error;
}

bool meshcore_contact_upsert(const meshcore_contact_t *src) {
  if (lora_session_nodes_acquire() != ESP_OK)
    return false;
  bool result = upsert_contact(src);
  lora_session_nodes_release();
  return result;
}

bool meshcore_contact_remove(const uint8_t pub_key[32]) {
  if (lora_session_nodes_acquire() != ESP_OK)
    return false;
  bool result = remove_contact(pub_key);
  lora_session_nodes_release();
  return result;
}

bool meshcore_contact_reset_path(const uint8_t pub_key[32]) {
  if (lora_session_nodes_acquire() != ESP_OK)
    return false;
  bool result = reset_path(pub_key);
  lora_session_nodes_release();
  return result;
}

size_t meshcore_contacts_count(void) {
  if (lora_session_nodes_acquire() != ESP_OK)
    return 0;
  size_t result = count_contacts();
  lora_session_nodes_release();
  return result;
}

esp_err_t meshcore_contacts_snapshot(uint16_t index, meshcore_contact_t *out, uint16_t *out_count) {
  if (out_count == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = lora_session_nodes_acquire();
  if (error != ESP_OK)
    return error;
  uint16_t count = 0;
  bool has_entry = false;
  for (size_t i = 0; i < MESHCORE_MAX_CONTACTS; ++i) {
    if (!s_contacts[i].is_used)
      continue;
    if (out != NULL && count == index) {
      *out = s_contacts[i];
      has_entry = true;
    }
    ++count;
  }
  *out_count = count;
  lora_session_nodes_release();
  return out != NULL && !has_entry ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t
mc_contact_update_path(const uint8_t pub_key[32], uint8_t encoded_length, const uint8_t *path) {
  if (pub_key == NULL || path == NULL)
    return ESP_ERR_INVALID_ARG;
  uint8_t hash_size = mc_parse_hash_size(encoded_length >> MC_PATH_HASH_SHIFT);
  size_t length = (encoded_length & MC_PATH_COUNT_MASK) * hash_size;
  if (hash_size == 0 || length > MESHCORE_MAX_PATH)
    return ESP_ERR_INVALID_ARG;
  esp_err_t error = lora_session_nodes_acquire();
  if (error != ESP_OK)
    return error;
  meshcore_contact_t *contact = mc_contact_find_mut(pub_key);
  if (contact == NULL) {
    error = ESP_ERR_NOT_FOUND;
  } else {
    contact->out_path_len = encoded_length;
    memset(contact->out_path, 0, sizeof(contact->out_path));
    memcpy(contact->out_path, path, length);
    contact->lastmod = meshcore_get_unix_time();
    mc_contacts_persist();
  }
  lora_session_nodes_release();
  return error;
}

static esp_err_t init_db(void) {
  memset(s_dedup, 0, sizeof(s_dedup));
  s_dedup_idx = 0;
  memset(s_pendings, 0, sizeof(s_pendings));
  esp_err_t error = channels_load_or_default();
  if (error != ESP_OK)
    return error;
  contacts_load();
  return ESP_OK;
}

static size_t count_contacts(void) {
  size_t n = 0;
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used)
      n++;
  }
  return n;
}

static bool upsert_contact(const meshcore_contact_t *src) {
  if (src == NULL)
    return false;
  meshcore_contact_t *slot = contact_alloc_slot(src->pub_key);
  if (slot == NULL)
    return false;

  bool is_keep_path = (src->out_path_len == MESHCORE_OUT_PATH_UNKNOWN && slot->is_used &&
                       slot->out_path_len != MESHCORE_OUT_PATH_UNKNOWN);
  uint8_t old_path[MESHCORE_MAX_PATH];
  uint8_t old_path_len = 0;
  if (is_keep_path) {
    old_path_len = slot->out_path_len;
    memcpy(old_path, slot->out_path, MESHCORE_MAX_PATH);
  }
  *slot = *src;
  slot->is_used = true;
  if (is_keep_path) {
    slot->out_path_len = old_path_len;
    memcpy(slot->out_path, old_path, MESHCORE_MAX_PATH);
  }
  if (slot->lastmod == 0)
    slot->lastmod = meshcore_get_unix_time();
  mc_contacts_persist();
  return true;
}

static bool remove_contact(const uint8_t pub_key[32]) {
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used && memcmp(s_contacts[i].pub_key, pub_key, 32) == 0) {
      memset(&s_contacts[i], 0, sizeof(meshcore_contact_t));
      mc_contacts_persist();
      return true;
    }
  }
  return false;
}

static bool reset_path(const uint8_t pub_key[32]) {
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used && memcmp(s_contacts[i].pub_key, pub_key, 32) == 0) {
      s_contacts[i].out_path_len = MESHCORE_OUT_PATH_UNKNOWN;
      memset(s_contacts[i].out_path, 0, MESHCORE_MAX_PATH);
      s_contacts[i].lastmod = meshcore_get_unix_time();
      mc_contacts_persist();
      return true;
    }
  }
  return false;
}

static bool channel_compute_hash(meshcore_channel_t *ch) {
  uint8_t h[32];
  if (meshcore_crypto_sha256(ch->secret, 16, h) != ESP_OK) {
    ch->is_used = false;
    return false;
  }
  ch->hash = h[0];
  return true;
}

static esp_err_t channels_load_or_default(void) {
  if (atomic_flag_test_and_set(&s_channel_writer))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = ESP_OK;
  meshcore_channel_t *candidate =
      heap_caps_calloc(1, sizeof(s_channels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Cannot allocate channel initialization buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  size_t length = sizeof(s_channels);
  error = mc_nvs_get_blob(MC_NVS_KEY_CHANNELS, candidate, &length);
  if (error == ESP_ERR_NVS_NOT_FOUND) {
    memset(candidate, 0, sizeof(s_channels));
    candidate[0].is_used = true;
    memcpy(candidate[0].secret, MC_PUBLIC_CHANNEL_SECRET, sizeof(candidate[0].secret));
    strcpy(candidate[0].name, "Public");
    if (!channel_compute_hash(&candidate[0])) {
      error = ESP_FAIL;
      goto cleanup;
    }
    error = mc_nvs_set_blob(MC_NVS_KEY_CHANNELS, candidate, sizeof(s_channels));
  } else if (error == ESP_OK && length != sizeof(s_channels)) {
    error = ESP_ERR_INVALID_SIZE;
  }
  if (error != ESP_OK)
    goto cleanup;
  for (size_t index = 0; index < MESHCORE_MAX_CHANNELS; ++index) {
    if (memchr(candidate[index].name, '\0', sizeof(candidate[index].name)) == NULL) {
      error = ESP_ERR_INVALID_ARG;
      goto cleanup;
    }
  }
  portENTER_CRITICAL(&s_channel_lock);
  memcpy(s_channels, candidate, sizeof(s_channels));
  s_channels_ready = true;
  portEXIT_CRITICAL(&s_channel_lock);
cleanup:
  free(candidate);
  atomic_flag_clear(&s_channel_writer);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Channel initialization failed: %s", esp_err_to_name(error));
  return error;
}

static esp_err_t
channel_update(uint8_t index, const char *name, const uint8_t *secret, bool is_rename) {
  if (index >= MESHCORE_MAX_CHANNELS ||
      (name != NULL && strnlen(name, MESHCORE_NAME_MAX) >= MESHCORE_NAME_MAX))
    return ESP_ERR_INVALID_ARG;
  if (atomic_flag_test_and_set(&s_channel_writer))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = ESP_OK;
  meshcore_channel_t *candidate =
      heap_caps_calloc(1, sizeof(s_channels), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Cannot allocate channel update buffer");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  portENTER_CRITICAL(&s_channel_lock);
  bool is_ready = s_channels_ready;
  memcpy(candidate, s_channels, sizeof(s_channels));
  portEXIT_CRITICAL(&s_channel_lock);
  if (!is_ready) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  meshcore_channel_t *channel = &candidate[index];
  bool is_empty = !is_rename;
  if (!is_rename && secret != NULL) {
    for (size_t offset = 0; offset < sizeof(channel->secret); ++offset) {
      if (secret[offset] != 0) {
        is_empty = false;
        break;
      }
    }
  }
  if (is_empty) {
    memset(channel, 0, sizeof(*channel));
  } else {
    if (is_rename) {
      if (!channel->is_used)
        esp_fill_random(channel->secret, sizeof(channel->secret));
    } else {
      memcpy(channel->secret, secret, sizeof(channel->secret));
    }
    channel->is_used = true;
    if (name != NULL)
      strcpy(channel->name, name);
    else
      channel->name[0] = '\0';
    if (!channel_compute_hash(channel)) {
      error = ESP_FAIL;
      goto cleanup;
    }
  }
  error = mc_nvs_set_blob(MC_NVS_KEY_CHANNELS, candidate, sizeof(s_channels));
  if (error == ESP_OK) {
    portENTER_CRITICAL(&s_channel_lock);
    memcpy(s_channels, candidate, sizeof(s_channels));
    portEXIT_CRITICAL(&s_channel_lock);
  }
cleanup:
  free(candidate);
  atomic_flag_clear(&s_channel_writer);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Channel save failed: %s", esp_err_to_name(error));
  else
    ESP_LOGI(TAG, "Channel %u saved", index);
  return error;
}

static void contacts_load(void) {
  size_t len = sizeof(s_contacts);
  esp_err_t err = mc_nvs_get_blob(MC_NVS_KEY_CONTACTS, s_contacts, &len);
  if (err != ESP_OK || len != sizeof(s_contacts)) {
    memset(s_contacts, 0, sizeof(s_contacts));
    return;
  }
  int n = 0;
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used)
      n++;
  }
  ESP_LOGI(TAG, "Contacts loaded from NVS: %d entries", n);
}

static meshcore_contact_t *contact_alloc_slot(const uint8_t pub_key[32]) {
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].is_used && memcmp(s_contacts[i].pub_key, pub_key, 32) == 0) {
      return &s_contacts[i];
    }
  }
  for (int i = 0; i < MESHCORE_MAX_CONTACTS; i++) {
    if (!s_contacts[i].is_used)
      return &s_contacts[i];
  }
  int oldest = 0;
  for (int i = 1; i < MESHCORE_MAX_CONTACTS; i++) {
    if (s_contacts[i].lastmod < s_contacts[oldest].lastmod)
      oldest = i;
  }
  return &s_contacts[oldest];
}
