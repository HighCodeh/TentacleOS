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

#include "mt_modules.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "meshtastic_nodedb.h"
#include "meshtastic_nvs.h"
#include "meshtastic_pki.h"
#include "mt_mod_admin.h"
#include "mt_mod_keyverify.h"
#include "mt_mod_neighborinfo.h"
#include "mt_mod_nodeinfo.h"
#include "mt_mod_position.h"
#include "mt_mod_routing.h"
#include "mt_mod_telemetry.h"
#include "mt_mod_text.h"
#include "mt_mod_traceroute.h"

static const char *TAG = "MT_MODULES";

static uint32_t s_our_node = 0;

#define DATA_VARINT_BYTES  10U
#define DATA_VARINT_SHIFT  7U
#define DATA_VARINT_MASK   0x7FU
#define DATA_VARINT_MORE   0x80U
#define DATA_FIXED32_BYTES 4U
#define DATA_FIXED64_BYTES 8U
#define DATA_MAX_FIELD     0x1FFFFFFFU

static bool
dec_varint(const uint8_t *buf, uint16_t length, uint16_t *out_used, uint64_t *out_value) {
  *out_used = 0;
  uint64_t value = 0;
  for (uint16_t index = 0; index < length && index < DATA_VARINT_BYTES; index++) {
    uint8_t byte = buf[index];
    if (index == DATA_VARINT_BYTES - 1 && byte > 1)
      return false;
    value |= (uint64_t)(byte & DATA_VARINT_MASK) << (index * DATA_VARINT_SHIFT);
    if (!(byte & DATA_VARINT_MORE)) {
      *out_used = index + 1;
      *out_value = value;
      return true;
    }
  }
  return false;
}

static bool parse_data(const uint8_t *data,
                       uint16_t length,
                       uint32_t *out_port,
                       const uint8_t **out_payload,
                       uint16_t *out_length,
                       uint32_t *out_request,
                       bool *out_wants_response) {
  if ((data == NULL && length != 0) || out_port == NULL || out_payload == NULL ||
      out_length == NULL)
    return false;
  *out_port = 0;
  *out_payload = NULL;
  *out_length = 0;
  if (out_request != NULL)
    *out_request = 0;
  if (out_wants_response != NULL)
    *out_wants_response = false;
  uint16_t offset = 0;
  while (offset < length) {
    uint64_t tag, value;
    uint16_t used;
    if (!dec_varint(data + offset, length - offset, &used, &tag))
      return false;
    offset += used;
    uint64_t field = tag >> 3;
    uint8_t wire = tag & 7;
    if (field == 0 || field > DATA_MAX_FIELD)
      return false;
    if (wire == 0) {
      if (!dec_varint(data + offset, length - offset, &used, &value))
        return false;
      offset += used;
      if (field == 1) {
        if (value > UINT32_MAX)
          return false;
        *out_port = value;
      } else if (field == 3 && out_wants_response != NULL) {
        *out_wants_response = value != 0;
      }
      continue;
    }
    uint64_t size;
    if (wire == 2) {
      if (!dec_varint(data + offset, length - offset, &used, &size))
        return false;
      offset += used;
    } else if (wire == 5) {
      size = DATA_FIXED32_BYTES;
    } else if (wire == 1) {
      size = DATA_FIXED64_BYTES;
    } else {
      return false;
    }
    if (size > (uint16_t)(length - offset))
      return false;
    if (field == 2 && wire == 2) {
      *out_payload = data + offset;
      *out_length = size;
    } else if (field == 6 && wire == 5 && out_request != NULL) {
      memcpy(out_request, data + offset, DATA_FIXED32_BYTES);
    }
    offset += (uint16_t)size;
  }
  return true;
}

bool mt_parse_data(const uint8_t *data_bytes,
                   uint16_t data_len,
                   uint32_t *out_portnum,
                   const uint8_t **out_payload,
                   uint16_t *out_payload_len,
                   uint32_t *out_request_id) {
  return parse_data(
      data_bytes, data_len, out_portnum, out_payload, out_payload_len, out_request_id, NULL);
}

esp_err_t mt_modules_init(uint32_t node_num) {
  s_our_node = node_num;

  esp_err_t ret = mt_nvs_init();
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "mt_nvs_init failed: %s", esp_err_to_name(ret));
    return ret;
  }

  mt_nodedb_init();
  mt_pki_init();

  mt_mod_admin_init(node_num);
  mt_mod_nodeinfo_init(node_num);
  mt_mod_position_init(node_num);
  mt_mod_text_init(node_num);
  mt_mod_routing_init(node_num);
  mt_mod_traceroute_init(node_num);
  mt_mod_telemetry_init(node_num);
  mt_mod_keyverify_init(node_num);
  mt_mod_neighborinfo_init(node_num);

  ESP_LOGI(TAG,
           "Initialized - 9 modules (Admin, NodeInfo, Position, Text, Routing, TraceRoute, "
           "Telemetry, KeyVerify, NeighborInfo)");
  return ESP_OK;
}

void mt_modules_dispatch(const mt_packet_meta_t *meta,
                         const uint8_t *data_bytes,
                         uint16_t data_len) {
  uint32_t portnum = 0;
  uint32_t request_id = 0;
  const uint8_t *payload = NULL;
  uint16_t payload_len = 0;

  bool wants_response = false;
  if (meta == NULL ||
      !parse_data(
          data_bytes, data_len, &portnum, &payload, &payload_len, &request_id, &wants_response)) {
    ESP_LOGW(TAG, "Malformed Data proto (%u bytes)", data_len);
    return;
  }

  mt_packet_meta_t m = *meta;
  m.request_id = request_id;
  m.want_response = wants_response;

  if (meta->from != 0 && meta->from != s_our_node && portnum != MT_PORT_NODEINFO &&
      mt_nodedb_get(meta->from) == NULL) {
    mt_mod_nodeinfo_request(meta->from);
  }

  switch (portnum) {
    case MT_PORT_TEXT_MESSAGE:
      mt_mod_text_on_received(&m, payload, payload_len, false);
      break;
    case MT_PORT_TEXT_COMPRESSED:
      mt_mod_text_on_received(&m, payload, payload_len, true);
      break;
    case MT_PORT_POSITION:
      mt_mod_position_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_NODEINFO:
      mt_mod_nodeinfo_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_ROUTING:
      mt_mod_routing_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_ADMIN:
      mt_mod_admin_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_TRACEROUTE:
      mt_mod_traceroute_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_TELEMETRY:
      mt_mod_telemetry_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_KEY_VERIFICATION:
      mt_mod_keyverify_on_received(&m, payload, payload_len);
      break;
    case MT_PORT_NEIGHBORINFO:
      mt_mod_neighborinfo_on_received(&m, payload, payload_len);
      break;
    default:
      break;
  }

  if (meta->to == s_our_node && meta->want_ack) {
    mt_mod_routing_maybe_send_ack(&m);
  }
}

void mt_modules_tick(void) {
  uint32_t now_s = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS / 1000);
  mt_mod_nodeinfo_tick(now_s);
  mt_mod_position_tick(now_s);
  mt_mod_telemetry_tick(now_s);
  mt_mod_neighborinfo_tick(now_s);
  mt_mod_admin_tick();
}
