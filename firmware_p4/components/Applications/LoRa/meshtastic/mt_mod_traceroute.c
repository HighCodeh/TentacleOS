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

#include "mt_mod_traceroute.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include "meshtastic_mesh.h"

static const char *TAG = "MT_MOD_TRACEROUTE";

#define MT_TRACE_HOP_LIMIT     3
#define MT_TRACE_VARINT_BYTES  10
#define MT_TRACE_FIXED32_BYTES 4
#define MT_TRACE_FIXED64_BYTES 8
#define MT_TRACE_MAX_FIELD     0x1FFFFFFF
#define MT_TRACE_VARINT_MASK   0x7F
#define MT_TRACE_VARINT_MORE   0x80
#define MT_TRACE_VARINT_SHIFT  7

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static const void *s_owner;
static char s_native_owner;
static uint32_t s_generation;
static bool s_is_sending;
static uint32_t s_node_num = 0;
static bool s_pending = false;
static uint32_t s_pending_target = 0;
static bool s_result_ready = false;
static uint32_t s_request_id;
static uint32_t s_result_hops[MT_TRACE_MAX_HOPS];
static int s_result_count = 0;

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

static uint16_t
enc_packed_fixed32(uint8_t *buf, uint8_t field_num, const uint32_t *values, int count) {
  buf[0] = (field_num << 3) | 2;
  uint16_t pos = 1 + enc_varint(&buf[1], 4 * count);
  for (int i = 0; i < count; i++) {
    memcpy(&buf[pos], &values[i], 4);
    pos += 4;
  }
  return pos;
}

static bool
dec_varint(const uint8_t *buf, uint16_t max_len, uint16_t *out_used, uint64_t *out_value) {
  uint64_t value = 0;
  *out_used = 0;
  for (uint16_t index = 0; index < max_len && index < MT_TRACE_VARINT_BYTES; index++) {
    uint8_t byte = buf[index];
    if (index == MT_TRACE_VARINT_BYTES - 1 && byte > 1)
      return false;
    value |= ((uint64_t)(byte & MT_TRACE_VARINT_MASK)) << (index * MT_TRACE_VARINT_SHIFT);
    if (!(byte & MT_TRACE_VARINT_MORE)) {
      *out_used = index + 1;
      *out_value = value;
      return true;
    }
  }
  return false;
}

static bool
decode_route(const uint8_t *payload, uint16_t length, uint32_t *out_hops, int *out_count) {
  uint16_t offset = 0;
  *out_count = 0;
  if (payload == NULL && length != 0)
    return false;
  while (offset < length) {
    uint16_t used;
    uint64_t tag;
    if (!dec_varint(payload + offset, length - offset, &used, &tag))
      return false;
    offset += used;
    uint64_t field = tag >> 3;
    uint8_t wire = tag & 7;
    if (field == 0 || field > MT_TRACE_MAX_FIELD)
      return false;
    uint64_t size = 0;
    if (wire == 0) {
      uint64_t ignored;
      if (!dec_varint(payload + offset, length - offset, &used, &ignored))
        return false;
      offset += used;
      continue;
    } else if (wire == 2) {
      if (!dec_varint(payload + offset, length - offset, &used, &size))
        return false;
      offset += used;
      if (field == 1 && size % MT_TRACE_FIXED32_BYTES != 0)
        return false;
    } else if (wire == 5) {
      size = MT_TRACE_FIXED32_BYTES;
    } else if (wire == 1) {
      size = MT_TRACE_FIXED64_BYTES;
    } else {
      return false;
    }
    if (size > (uint16_t)(length - offset))
      return false;
    if (field == 1 && (wire == 2 || wire == 5)) {
      for (uint16_t index = 0; index < size && *out_count < MT_TRACE_MAX_HOPS;
           index += MT_TRACE_FIXED32_BYTES) {
        memcpy(&out_hops[(*out_count)++], payload + offset + index, MT_TRACE_FIXED32_BYTES);
      }
    }
    offset += (uint16_t)size;
  }
  return true;
}

void mt_mod_traceroute_init(uint32_t node_num) {
  portENTER_CRITICAL(&s_lock);
  s_generation++;
  s_node_num = node_num;
  s_owner = NULL;
  s_pending = false;
  s_result_ready = false;
  s_result_count = 0;
  s_pending_target = 0;
  s_request_id = 0;
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "Initialized");
}

void mt_mod_traceroute_on_received(const mt_packet_meta_t *meta,
                                   const uint8_t *payload,
                                   uint16_t len) {
  uint32_t route_hops[MT_TRACE_MAX_HOPS];
  int route_count = 0;

  if (meta == NULL || !decode_route(payload, len, route_hops, &route_count))
    return;

  ESP_LOGI(TAG,
           "TraceRoute received from 0x%08lX hops=%d target=0x%08lX",
           (unsigned long)meta->from,
           route_count,
           (unsigned long)meta->to);

  portENTER_CRITICAL(&s_lock);
  uint32_t node_num = s_node_num;
  if (s_pending && meta->to == node_num && !meta->want_response && meta->from == s_pending_target &&
      s_request_id != 0 && meta->request_id == s_request_id) {
    s_result_count = 0;
    for (int k = 0; k < route_count && s_result_count < MT_TRACE_MAX_HOPS; k++)
      s_result_hops[s_result_count++] = route_hops[k];

    s_result_ready = true;
    s_pending = false;
    int count = s_result_count;
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "TraceRoute result from 0x%08lX (%d hops)", (unsigned long)meta->from, count);
    return;
  }

  portEXIT_CRITICAL(&s_lock);
  if (meta->to != node_num || !meta->want_response)
    return;

  uint32_t route[MT_TRACE_MAX_HOPS + 1];
  int n = 0;
  for (int k = 0; k < route_count && n < MT_TRACE_MAX_HOPS; k++) {
    route[n++] = route_hops[k];
  }
  route[n++] = node_num;

  uint8_t buf[80];
  uint16_t blen = enc_packed_fixed32(buf, 1, route, n);

  ESP_LOGI(TAG, "Replying TraceRoute -> 0x%08lX (%d hops)", (unsigned long)meta->from, n);
  meshtastic_mesh_send_data(meta->from,
                            meta->channel,
                            MT_TRACE_HOP_LIMIT,
                            MT_PORT_TRACEROUTE,
                            buf,
                            blen,
                            meta->id,
                            false,
                            false);
}

static bool remember_packet(uint32_t packet_id, void *context) {
  uint32_t generation = *(uint32_t *)context;
  portENTER_CRITICAL(&s_lock);
  bool is_current = s_pending && generation == s_generation;
  if (is_current)
    s_request_id = packet_id;
  portEXIT_CRITICAL(&s_lock);
  return is_current;
}

esp_err_t mt_mod_traceroute_start_owned(uint32_t to, const void *owner) {
  if (owner == NULL || to == 0 || to == UINT32_MAX)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_node_num == 0 || to == s_node_num || s_pending || s_is_sending ||
      (s_owner != NULL && s_owner != owner)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  uint32_t generation = ++s_generation;
  s_owner = owner;
  s_is_sending = true;
  s_pending = true;
  s_pending_target = to;
  s_request_id = 0;
  s_result_ready = false;
  s_result_count = 0;
  portEXIT_CRITICAL(&s_lock);
  uint8_t req = 0;
  esp_err_t error = meshtastic_mesh_send_data_tracked(to,
                                                      0,
                                                      MT_TRACE_HOP_LIMIT,
                                                      MT_PORT_TRACEROUTE,
                                                      &req,
                                                      0,
                                                      0,
                                                      false,
                                                      true,
                                                      remember_packet,
                                                      &generation);
  portENTER_CRITICAL(&s_lock);
  s_is_sending = false;
  if (error != ESP_OK) {
    if (generation == s_generation) {
      s_pending = false;
      s_result_ready = false;
      s_owner = NULL;
    }
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGW(TAG, "Cannot queue traceroute: %s", esp_err_to_name(error));
    return error;
  }
  portEXIT_CRITICAL(&s_lock);
  ESP_LOGI(TAG, "TraceRoute queued -> 0x%08lX", (unsigned long)to);
  return ESP_OK;
}

esp_err_t mt_mod_traceroute_cancel_owned(const void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_owner != NULL && s_owner != owner) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_generation++;
  s_owner = NULL;
  s_pending = false;
  s_result_ready = false;
  s_result_count = 0;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

esp_err_t mt_mod_traceroute_snapshot(const void *owner, mt_mod_traceroute_snapshot_t *out) {
  if (owner == NULL || out == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  memset(out, 0, sizeof(*out));
  if (s_owner != owner) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  out->is_pending = s_pending;
  out->is_ready = s_result_ready;
  out->target = s_pending_target;
  out->count = s_result_ready ? s_result_count : 0;
  memcpy(out->hops, s_result_hops, out->count * sizeof(out->hops[0]));
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

esp_err_t mt_mod_traceroute_start(uint32_t to) {
  return mt_mod_traceroute_start_owned(to, &s_native_owner);
}

void mt_mod_traceroute_cancel(void) {
  (void)mt_mod_traceroute_cancel_owned(&s_native_owner);
}

bool mt_mod_traceroute_is_pending(void) {
  mt_mod_traceroute_snapshot_t snapshot;
  return mt_mod_traceroute_snapshot(&s_native_owner, &snapshot) == ESP_OK && snapshot.is_pending;
}

bool mt_mod_traceroute_get_result(uint32_t *out_hops, int *out_count, uint32_t *out_target) {
  mt_mod_traceroute_snapshot_t snapshot;
  if (mt_mod_traceroute_snapshot(&s_native_owner, &snapshot) != ESP_OK || !snapshot.is_ready)
    return false;
  if (out_hops != NULL)
    memcpy(out_hops, snapshot.hops, snapshot.count * sizeof(snapshot.hops[0]));
  if (out_count != NULL)
    *out_count = snapshot.count;
  if (out_target != NULL)
    *out_target = snapshot.target;
  return true;
}
