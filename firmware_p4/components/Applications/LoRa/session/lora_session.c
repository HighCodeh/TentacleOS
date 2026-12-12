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

#include "lora_session.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "meshcore.h"
#include "meshcore_app.h"
#include "meshcore_phone_bridge.h"
#include "meshtastic_app.h"
#include "meshtastic_mesh.h"
#include "meshtastic_nodedb.h"
#include "meshtastic_phone_bridge.h"
#include "power_manager.h"
#include "sx1262.h"
#include "sx1262_regs.h"

#define TX_QUEUE_DEPTH  4
#define MSG_RING        24
#define MT_BROADCAST    0xFFFFFFFFu
#define MC_PUBLIC_CHAN  0
#define SESSION_LOCK_MS 50

static const char *TAG = "LORA_SESSION";

static _Atomic(lora_proto_t) s_proto = LORA_PROTO_NONE;
static _Atomic(void *) s_radio_owner;
static atomic_bool s_is_ready;
static void *s_stack_owner;
EXT_RAM_BSS_ATTR static lora_msg_t s_msgs[MSG_RING];
static uint16_t s_head = 0;
static uint16_t s_count = 0;
static uint32_t s_total = 0;
static _Atomic(SemaphoreHandle_t) s_lock;
static _Atomic(SemaphoreHandle_t) s_nodes_lock;
static bool s_no_sleep_held = false;
static atomic_flag s_is_starting = ATOMIC_FLAG_INIT;
EXT_RAM_BSS_ATTR static char s_tx_text[TX_QUEUE_DEPTH][sizeof(((lora_msg_t *)0)->text)];
static const sx1262_config_t *s_start_radio;
EXT_RAM_BSS_ATTR static uint8_t s_tx_peer[TX_QUEUE_DEPTH][32];
static uint8_t s_tx_kind[TX_QUEUE_DEPTH]; /* 0 broadcast, 1 direct, 2 advert */
static uint16_t s_tx_head;
static uint16_t s_tx_count;
static lora_tx_status_t s_tx_status;

static SemaphoreHandle_t ensure_mutex(_Atomic(SemaphoreHandle_t) *slot) {
  SemaphoreHandle_t mutex = atomic_load(slot);
  if (mutex != NULL)
    return mutex;
  SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Failed to allocate session mutex");
    return NULL;
  }
  if (!atomic_compare_exchange_strong(slot, &mutex, candidate)) {
    vSemaphoreDelete(candidate);
    return mutex;
  }
  return candidate;
}

static SemaphoreHandle_t ring_mutex(void) {
  return ensure_mutex(&s_lock);
}

esp_err_t lora_session_nodes_acquire(void) {
  SemaphoreHandle_t mutex = ensure_mutex(&s_nodes_lock);
  if (mutex == NULL)
    return ESP_ERR_NO_MEM;
  return xSemaphoreTake(mutex, pdMS_TO_TICKS(SESSION_LOCK_MS)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void lora_session_nodes_release(void) {
  xSemaphoreGive(atomic_load(&s_nodes_lock));
}

static bool ring_lock(void) {
  SemaphoreHandle_t mutex = ring_mutex();
  return mutex != NULL && xSemaphoreTake(mutex, pdMS_TO_TICKS(SESSION_LOCK_MS)) == pdTRUE;
}

static void ring_unlock(void) {
  if (s_lock != NULL)
    xSemaphoreGive(s_lock);
}

static void ring_push_detail(bool outgoing,
                             const char *who,
                             const char *text,
                             bool has_rf,
                             int16_t rssi_dbm,
                             int8_t snr_db) {
  if (!ring_lock())
    return;

  uint16_t slot;
  if (s_count < MSG_RING) {
    slot = (uint16_t)((s_head + s_count) % MSG_RING);
    s_count++;
  } else {
    slot = s_head;
    s_head = (uint16_t)((s_head + 1) % MSG_RING);
  }

  lora_msg_t *m = &s_msgs[slot];
  m->outgoing = outgoing;
  m->has_rf = has_rf;
  m->rssi_dbm = rssi_dbm;
  m->snr_db = snr_db;
  m->proto = atomic_load(&s_proto);
  snprintf(m->who, sizeof(m->who), "%s", (who != NULL) ? who : "");
  snprintf(m->text, sizeof(m->text), "%s", (text != NULL) ? text : "");
  s_total++;

  ring_unlock();
}

static void ring_push(bool outgoing, const char *who, const char *text) {
  ring_push_detail(outgoing, who, text, false, 0, 0);
}

esp_err_t lora_session_tx_status(lora_tx_status_t *out) {
  if (out == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!ring_lock())
    return ESP_ERR_TIMEOUT;
  *out = s_tx_status;
  out->queued = s_tx_count;
  ring_unlock();
  return ESP_OK;
}

typedef struct {
  lora_proto_t proto;
  uint8_t identity[32];
  uint8_t length;
  int16_t rssi;
  float snr;
  int64_t heard_us;
} lora_observation_t;

/* Separate from persisted contacts: old boot timestamps cannot imply presence. */
EXT_RAM_BSS_ATTR static lora_observation_t s_observations[LORA_NODE_CAPACITY];

void lora_session_note_node_rx(
    lora_proto_t proto, const uint8_t *identity, uint8_t length, int16_t rssi, float snr) {
  if (identity == NULL || !((proto == LORA_PROTO_MESHTASTIC && length == 4) ||
                            (proto == LORA_PROTO_MESHCORE && length == 32)))
    return;
  if (lora_session_nodes_acquire() != ESP_OK)
    return;
  unsigned slot = 0;
  for (unsigned i = 0; i < LORA_NODE_CAPACITY; ++i) {
    lora_observation_t *entry = &s_observations[i];
    if (entry->length == 0 || (entry->proto == proto && entry->length == length &&
                               memcmp(entry->identity, identity, length) == 0)) {
      slot = i;
      break;
    }
    if (entry->heard_us < s_observations[slot].heard_us)
      slot = i;
  }
  lora_observation_t *entry = &s_observations[slot];
  entry->proto = proto;
  entry->length = length;
  memcpy(entry->identity, identity, length);
  entry->heard_us = esp_timer_get_time();
  entry->rssi = rssi;
  entry->snr = snr;
  lora_session_nodes_release();
}

static esp_err_t node_observation(lora_proto_t proto, lora_node_t *out) {
  esp_err_t error = lora_session_nodes_acquire();
  if (error != ESP_OK)
    return error;
  for (unsigned i = 0; i < LORA_NODE_CAPACITY; ++i) {
    const lora_observation_t *entry = &s_observations[i];
    if (entry->proto != proto || entry->length != out->identity_len ||
        memcmp(entry->identity, out->identity, out->identity_len) != 0)
      continue;
    int64_t elapsed = (esp_timer_get_time() - entry->heard_us) / 1000000;
    out->has_seen = true;
    out->seen_age_s = elapsed < 0 ? 0 : elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
    out->has_rf = true;
    out->rssi = entry->rssi;
    out->snr = entry->snr;
    break;
  }
  lora_session_nodes_release();
  return ESP_OK;
}

static esp_err_t stop_protocol(lora_proto_t proto);

static esp_err_t start_protocol(lora_proto_t proto) {
  if (ring_mutex() == NULL)
    return ESP_ERR_NO_MEM;

  if (s_proto != LORA_PROTO_NONE) {
    if (s_proto == proto && atomic_load(&s_is_ready))
      return ESP_OK;
    ESP_LOGW(TAG, "Radio owned by proto %d; stop it before switching", (int)s_proto);
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t ownership_error = lora_session_radio_reserve(&s_proto);
  if (ownership_error != ESP_OK)
    return ownership_error;

  if (!s_no_sleep_held) {
    esp_err_t pm_err = power_manager_no_sleep_acquire();
    if (pm_err != ESP_OK) {
      ESP_LOGE(TAG, "Cannot hold radio power state: %s", esp_err_to_name(pm_err));
      lora_session_radio_release(&s_proto);
      return pm_err;
    }
    s_no_sleep_held = true;
  }

  s_proto = proto;
  esp_err_t err;
  switch (proto) {
    case LORA_PROTO_MESHTASTIC:
      err = meshtastic_app_start();
      break;
    case LORA_PROTO_MESHCORE:
      err = meshcore_app_start();
      break;
    default:
      if (s_no_sleep_held) {
        (void)power_manager_no_sleep_release();
        s_no_sleep_held = false;
      }
      return ESP_ERR_INVALID_ARG;
  }

  if (err == ESP_OK) {
    atomic_store(&s_is_ready, true);
    ESP_LOGI(TAG, "Started proto %d", (int)proto);
  } else {
    ESP_LOGE(TAG, "Start proto %d failed: %s", (int)proto, esp_err_to_name(err));
    (void)stop_protocol(proto);
  }
  return err;
}

static esp_err_t
start_session(lora_proto_t proto, void *owner, bool *out_owned, const sx1262_config_t *radio) {
  if (out_owned != NULL)
    *out_owned = false;
  if (proto != LORA_PROTO_MESHTASTIC && proto != LORA_PROTO_MESHCORE)
    return ESP_ERR_INVALID_ARG;
  if (atomic_flag_test_and_set(&s_is_starting))
    return ESP_ERR_INVALID_STATE;
  s_start_radio = radio;
  bool is_existing = s_proto != LORA_PROTO_NONE;
  if (!is_existing)
    s_stack_owner = owner;
  esp_err_t error = is_existing && (out_owned != NULL || s_stack_owner != NULL)
                        ? ESP_ERR_INVALID_STATE
                        : start_protocol(proto);
  if (s_proto == LORA_PROTO_NONE)
    s_stack_owner = NULL;
  if (!is_existing && out_owned != NULL)
    *out_owned = s_proto == proto;
  s_start_radio = NULL;
  atomic_flag_clear(&s_is_starting);
  return error;
}

esp_err_t lora_session_start(lora_proto_t proto) {
  return start_session(proto, NULL, NULL, NULL);
}

esp_err_t lora_session_start_owned(lora_proto_t proto, void *owner, bool *out_owned) {
  if (out_owned == NULL || owner == NULL)
    return ESP_ERR_INVALID_ARG;
  return start_session(proto, owner, out_owned, NULL);
}

esp_err_t lora_session_start_radio_owned(lora_proto_t proto,
                                         void *owner,
                                         const sx1262_config_t *radio,
                                         bool *out_owned) {
  if (out_owned != NULL)
    *out_owned = false;
  if (owner == NULL || out_owned == NULL || radio == NULL || radio->frequency_hz < 863000000 ||
      radio->frequency_hz > 928000000 || radio->tx_power_dbm < -9 || radio->tx_power_dbm > 14 ||
      radio->sf < 7 || radio->sf > 12 || radio->cr < 1 || radio->cr > 4 ||
      (radio->bw != SX1262_LORA_BW_125 && radio->bw != SX1262_LORA_BW_250 &&
       radio->bw != SX1262_LORA_BW_500))
    return ESP_ERR_INVALID_ARG;
  return start_session(proto, owner, out_owned, radio);
}

bool lora_session_radio_is_overridden(void) {
  return s_start_radio != NULL;
}

void lora_session_apply_start_radio(sx1262_config_t *radio) {
  if (radio == NULL || s_start_radio == NULL)
    return;
  radio->frequency_hz = s_start_radio->frequency_hz;
  radio->tx_power_dbm = s_start_radio->tx_power_dbm;
  radio->sf = s_start_radio->sf;
  radio->bw = s_start_radio->bw;
  radio->cr = s_start_radio->cr;
  ESP_LOGI(TAG,
           "Volatile PHY hz=%lu dbm=%d sf=%u bw=%u cr=%u sync=%04x",
           (unsigned long)radio->frequency_hz,
           radio->tx_power_dbm,
           radio->sf,
           radio->bw,
           radio->cr,
           radio->sync_word);
}

esp_err_t lora_session_radio_reserve(void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  void *expected = NULL;
  return atomic_compare_exchange_strong(&s_radio_owner, &expected, owner) ? ESP_OK
                                                                          : ESP_ERR_INVALID_STATE;
}

esp_err_t lora_session_radio_release(void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  void *expected = owner;
  return atomic_compare_exchange_strong(&s_radio_owner, &expected, NULL) ? ESP_OK
                                                                         : ESP_ERR_INVALID_STATE;
}

static esp_err_t stop_session(lora_proto_t proto, void *owner) {
  if (atomic_flag_test_and_set(&s_is_starting))
    return ESP_ERR_INVALID_STATE;
  esp_err_t error = proto != LORA_PROTO_NONE && s_proto == proto && s_stack_owner == owner
                        ? stop_protocol(proto)
                        : ESP_ERR_NOT_FOUND;
  atomic_flag_clear(&s_is_starting);
  return error;
}

esp_err_t lora_session_stop(lora_proto_t proto) {
  return stop_session(proto, NULL);
}

esp_err_t lora_session_stop_owned(lora_proto_t proto, void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  return stop_session(proto, owner);
}

static esp_err_t stop_protocol(lora_proto_t proto) {
  atomic_store(&s_is_ready, false);
  esp_err_t error = proto == LORA_PROTO_MESHTASTIC ? meshtastic_app_stop() : meshcore_app_stop();
  if (error != ESP_OK)
    return error;
  error = sx1262_deinit();
  if (error != ESP_OK)
    return error;
  if (s_no_sleep_held) {
    error = power_manager_no_sleep_release();
    if (error != ESP_OK)
      return error;
    s_no_sleep_held = false;
  }
  if (!ring_lock())
    return ESP_ERR_TIMEOUT;
  s_tx_head = 0;
  s_tx_count = 0;
  memset(&s_tx_status, 0, sizeof(s_tx_status));
  ring_unlock();
  s_proto = LORA_PROTO_NONE;
  s_stack_owner = NULL;
  return lora_session_radio_release(&s_proto);
}

lora_proto_t lora_session_active(void) {
  return atomic_load(&s_is_ready) ? s_proto : LORA_PROTO_NONE;
}

static esp_err_t send_text(const char *text) {
  if (text == NULL || text[0] == '\0')
    return ESP_ERR_INVALID_ARG;

  esp_err_t err;
  switch (s_proto) {
    case LORA_PROTO_MESHTASTIC:
      err = meshtastic_mesh_send_text(text, MT_BROADCAST);
      break;
    case LORA_PROTO_MESHCORE:
      err = meshcore_send_grp_txt(MC_PUBLIC_CHAN, text);
      break;
    default:
      return ESP_ERR_INVALID_STATE;
  }

  if (err == ESP_OK)
    ring_push(true, "me", text);
  return err;
}

static esp_err_t queue_text(const char *text, const uint8_t *peer, uint8_t peer_len, uint8_t kind) {
  if (text == NULL)
    return ESP_ERR_INVALID_ARG;
  size_t length = strnlen(text, sizeof(s_tx_text[0]));
  if (length == 0 || length == sizeof(s_tx_text[0]))
    return ESP_ERR_INVALID_ARG;
  if (s_proto == LORA_PROTO_NONE || !atomic_load(&s_is_ready))
    return ESP_ERR_INVALID_STATE;
  if (!ring_lock())
    return ESP_ERR_TIMEOUT;
  if (!atomic_load(&s_is_ready) || s_proto == LORA_PROTO_NONE ||
      (kind == 1 && (peer == NULL || peer_len != (s_proto == LORA_PROTO_MESHTASTIC ? 4 : 32)))) {
    ring_unlock();
    return ESP_ERR_INVALID_STATE;
  }
  esp_err_t error = ESP_ERR_TIMEOUT;
  if (s_tx_count < TX_QUEUE_DEPTH) {
    uint16_t slot = (s_tx_head + s_tx_count) % TX_QUEUE_DEPTH;
    memcpy(s_tx_text[slot], text, length + 1);
    s_tx_kind[slot] = kind;
    memset(s_tx_peer[slot], 0, sizeof(s_tx_peer[slot]));
    if (peer != NULL)
      memcpy(s_tx_peer[slot], peer, peer_len);
    s_tx_count++;
    error = ESP_OK;
  }
  ring_unlock();
  return error;
}

esp_err_t lora_session_send_text(const char *text) {
  return queue_text(text, NULL, 0, 0);
}

esp_err_t lora_session_send_direct(const char *text, const uint8_t *peer, uint8_t peer_len) {
  lora_proto_t proto = lora_session_active();
  if (peer == NULL || (proto == LORA_PROTO_MESHTASTIC ? peer_len != 4 : peer_len != 32))
    return ESP_ERR_INVALID_ARG;
  return queue_text(text, peer, peer_len, 1);
}

esp_err_t lora_session_advertise(void) {
  return queue_text("advert", NULL, 0, 2);
}

void lora_session_process_tx(lora_proto_t proto) {
  if (proto == LORA_PROTO_NONE || s_proto != proto || !ring_lock())
    return;
  char text[sizeof(s_tx_text[0])];
  uint8_t peer[32];
  uint8_t kind = 0;
  bool has_text = s_tx_count != 0;
  if (has_text) {
    memcpy(text, s_tx_text[s_tx_head], sizeof(text));
    memcpy(peer, s_tx_peer[s_tx_head], sizeof(peer));
    kind = s_tx_kind[s_tx_head];
    s_tx_head = (s_tx_head + 1) % TX_QUEUE_DEPTH;
    s_tx_count--;
    s_tx_status.processing = true;
  }
  ring_unlock();
  if (has_text) {
    esp_err_t error;
    if (kind == 2) {
      error = proto == LORA_PROTO_MESHTASTIC ? meshtastic_mesh_send_nodeinfo()
                                             : meshcore_send_advert_throttled();
    } else if (kind == 1) {
      if (proto == LORA_PROTO_MESHTASTIC) {
        uint32_t to = ((uint32_t)peer[0] << 24) | ((uint32_t)peer[1] << 16) |
                      ((uint32_t)peer[2] << 8) | peer[3];
        error = meshtastic_mesh_send_text(text, to);
      } else {
        uint32_t ack = 0;
        error = meshcore_send_direct_msg(peer, text, meshcore_get_unix_time(), 0, &ack);
        ESP_LOGI(
            TAG, "DM expected_ack=%08lx result=%s", (unsigned long)ack, esp_err_to_name(error));
      }
      if (error == ESP_OK)
        ring_push(true, "direct", text);
    } else {
      error = send_text(text);
    }
    ESP_LOGI(TAG, "Queue result kind=%u result=%s", kind, esp_err_to_name(error));
    if (ring_lock()) {
      s_tx_status.processing = false;
      s_tx_status.completed++;
      s_tx_status.last_error = error;
      ring_unlock();
    }
    if (error != ESP_OK)
      ESP_LOGW(TAG, "Queued text failed: %s", esp_err_to_name(error));
  }
}

uint16_t lora_session_msg_count(void) {
  uint16_t n = 0;
  if (ring_lock()) {
    n = s_count;
    ring_unlock();
  }
  return n;
}

esp_err_t lora_session_msg_cursor(uint32_t *out_seq) {
  if (out_seq == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!ring_lock())
    return ESP_ERR_TIMEOUT;
  *out_seq = s_total;
  ring_unlock();
  return ESP_OK;
}

uint16_t lora_session_msg_since(uint32_t *io_seq, lora_msg_t *out, uint16_t max) {
  if (io_seq == NULL || out == NULL || max == 0)
    return 0;

  uint16_t copied = 0;
  if (ring_lock()) {
    uint32_t oldest = s_total - s_count;
    if ((uint32_t)(s_total - *io_seq) > s_count)
      *io_seq = oldest;
    while (*io_seq != s_total && copied < max) {
      uint16_t rel = (uint16_t)(*io_seq - oldest);
      out[copied] = s_msgs[(s_head + rel) % MSG_RING];
      copied++;
      (*io_seq)++;
    }
    ring_unlock();
  }
  return copied;
}

esp_err_t lora_session_peer_key(const uint8_t *peer,
                                uint8_t peer_len,
                                uint8_t out_key[LORA_SESSION_PUBLIC_KEY_BYTES],
                                bool *out_has_key) {
  if (peer == NULL || out_key == NULL || out_has_key == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_has_key = false;
  memset(out_key, 0, LORA_SESSION_PUBLIC_KEY_BYTES);
  lora_proto_t protocol = lora_session_active();
  if (protocol != LORA_PROTO_MESHTASTIC && protocol != LORA_PROTO_MESHCORE)
    return ESP_ERR_INVALID_STATE;
  if (peer_len !=
      (protocol == LORA_PROTO_MESHTASTIC ? sizeof(uint32_t) : LORA_SESSION_PUBLIC_KEY_BYTES))
    return ESP_ERR_INVALID_ARG;
  uint16_t count = 0;
  esp_err_t error = protocol == LORA_PROTO_MESHTASTIC ? mt_nodedb_snapshot(0, NULL, &count)
                                                      : meshcore_contacts_snapshot(0, NULL, &count);
  if (error != ESP_OK)
    return error;
  uint32_t node_num = 0;
  if (protocol == LORA_PROTO_MESHTASTIC) {
    for (uint8_t index = 0; index < sizeof(node_num); index++)
      node_num = (node_num << 8) | peer[index];
  }
  for (uint16_t index = 0; index < count; index++) {
    if (lora_session_active() != protocol)
      return ESP_ERR_INVALID_STATE;
    uint16_t current_count;
    if (protocol == LORA_PROTO_MESHTASTIC) {
      mt_node_entry_t entry;
      error = mt_nodedb_snapshot(index, &entry, &current_count);
      if (error != ESP_OK)
        return error;
      if (entry.num != node_num)
        continue;
      if (entry.has_public_key) {
        memcpy(out_key, entry.public_key, LORA_SESSION_PUBLIC_KEY_BYTES);
        *out_has_key = true;
      }
      return ESP_OK;
    }
    meshcore_contact_t entry;
    error = meshcore_contacts_snapshot(index, &entry, &current_count);
    if (error != ESP_OK)
      return error;
    if (memcmp(entry.pub_key, peer, LORA_SESSION_PUBLIC_KEY_BYTES) != 0)
      continue;
    memcpy(out_key, entry.pub_key, LORA_SESSION_PUBLIC_KEY_BYTES);
    *out_has_key = true;
    return ESP_OK;
  }
  return ESP_ERR_NOT_FOUND;
}

esp_err_t lora_session_nodes_snapshot(uint16_t index, lora_node_t *out, uint16_t *out_count) {
  if (out_count == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_count = 0;
  if (out != NULL)
    memset(out, 0, sizeof(*out));
  if (s_proto == LORA_PROTO_MESHTASTIC) {
    mt_node_entry_t entry;
    esp_err_t error = mt_nodedb_snapshot(index, out != NULL ? &entry : NULL, out_count);
    if (error == ESP_OK && out != NULL) {
      const char *name = entry.long_name[0] != '\0' ? entry.long_name : entry.id;
      size_t capacity = name == entry.id ? sizeof(entry.id) : sizeof(entry.long_name);
      size_t length = strnlen(name, capacity);
      if (length >= sizeof(out->name))
        length = sizeof(out->name) - 1;
      memcpy(out->name, name, length);
      out->rssi = entry.rssi;
      out->snr = entry.snr;
      out->identity_len = 4;
      for (unsigned i = 0; i < out->identity_len; ++i)
        out->identity[i] = (uint8_t)(entry.num >> ((3 - i) * 8));
      return node_observation(LORA_PROTO_MESHTASTIC, out);
    }
    return error;
  }
  if (s_proto == LORA_PROTO_MESHCORE) {
    meshcore_contact_t entry;
    esp_err_t error = meshcore_contacts_snapshot(index, out != NULL ? &entry : NULL, out_count);
    if (error == ESP_OK && out != NULL) {
      memcpy(out->name, entry.name, sizeof(out->name) - 1);
      out->identity_len = sizeof(entry.pub_key);
      memcpy(out->identity, entry.pub_key, sizeof(entry.pub_key));
      return node_observation(LORA_PROTO_MESHCORE, out);
    }
    return error;
  }
  return ESP_ERR_INVALID_STATE;
}

uint16_t lora_session_node_count(void) {
  uint16_t count = 0;
  (void)lora_session_nodes_snapshot(0, NULL, &count);
  return count;
}

bool lora_session_node_get(uint16_t idx, lora_node_t *out) {
  uint16_t count;
  return out != NULL && lora_session_nodes_snapshot(idx, out, &count) == ESP_OK;
}

void lora_session_on_rx_text(const char *who, const char *text) {
  ring_push(false, who, text);
}

void lora_session_on_rx_radio(const char *who, const char *text, int16_t rssi_dbm, int8_t snr_db) {
  ring_push_detail(false, who, text, true, rssi_dbm, snr_db);
}

bool lora_session_app_connected(void) {
  switch (s_proto) {
    case LORA_PROTO_MESHTASTIC:
      return meshtastic_phone_bridge_is_subscribed();
    case LORA_PROTO_MESHCORE:
      return meshcore_phone_bridge_is_subscribed();
    default:
      return false;
  }
}

esp_err_t lora_session_app_connect(void) {
  switch (s_proto) {
    case LORA_PROTO_MESHTASTIC:
      return meshtastic_phone_bridge_ble_start();
    case LORA_PROTO_MESHCORE:
      return meshcore_phone_bridge_ble_start();
    default:
      return ESP_ERR_INVALID_STATE;
  }
}
