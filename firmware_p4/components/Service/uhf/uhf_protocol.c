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

#include "uhf_protocol.h"

#include <string.h>

#include "esp_log.h"

/* NRP sections 3.1 and 5.2.23; source and USB transport evidence live in docs/uhf/README.md. */
#define FRAME_MARKER               0x5AU
#define FRAME_HEADER_BYTES         7U
#define FRAME_CRC_BYTES            2U
#define FRAME_OVERHEAD_BYTES       (FRAME_HEADER_BYTES + FRAME_CRC_BYTES)
#define CONTROL_TYPE_OFFSET        1U
#define CONTROL_VERSION_OFFSET     2U
#define CONTROL_CLASS_OFFSET       3U
#define CONTROL_MESSAGE_OFFSET     4U
#define FRAME_LENGTH_OFFSET        5U
#define CONTROL_VERSION            1U
#define CONTROL_FLAGS_UNSUPPORTED  0xE0U
#define CONTROL_APP                0x01U
#define CONTROL_RFID               0x02U
#define CONTROL_UPLOAD             0x10U
#define MESSAGE_READER_INFO        0x00U
#define MESSAGE_EPC                0x00U
#define MESSAGE_END                0x01U
#define MESSAGE_INVENTORY          0x10U
#define MESSAGE_STOP               0xFFU
#define INTEGER_U16_BYTES          2U
#define INTEGER_U32_BYTES          4U
#define INTEGER_U64_BYTES          8U
#define BITS_PER_BYTE              8U
#define CRC_TOP_BIT                0x8000U
#define CRC_POLYNOMIAL             0x1021U
#define NIBBLE_BITS                4U
#define NIBBLE_MASK                0x0FU
#define EPC_REQUIRED_TRAILER_BYTES 3U
#define INVENTORY_PAYLOAD_BYTES    5U
#define INVENTORY_ANTENNA_OFFSET   3U
#define INVENTORY_MODE_OFFSET      4U
#define ANTENNA_ONE_MASK           1U
#define PID_RSSI                   0x01U
#define PID_READ_STATUS            0x02U
#define PID_TID                    0x03U
#define PID_USER                   0x04U
#define PID_RESERVED               0x05U
#define PID_SUB_ANTENNA            0x06U
#define PID_UTC                    0x07U
#define PID_FREQUENCY              0x08U
#define PID_PHASE                  0x09U
#define PID_EPC_DATA               0x0AU
#define PID_LTU27                  0x11U
#define PID_LTU31                  0x12U
#define PID_TEMPERATURE            0x13U
#define PID_RSSI_DBM               0x14U
#define PID_TAG_CRC                0x15U
#define PID_UDP_SEQUENCE           0x21U
#define PID_ACK_SEQUENCE           0x22U

static const char *TAG = "UHF_PROTOCOL";
static const char HEX_DIGITS[] = "0123456789ABCDEF";

static uint16_t read_u16(const uint8_t *data);
static uint16_t crc16(const uint8_t *data, size_t length);
static void consume(uhf_protocol_t *parser, size_t length);
static void process(uhf_protocol_t *parser);
static void dispatch(uhf_protocol_t *parser, size_t length);
static bool decode_tag(const uint8_t *payload, size_t length, uhf_protocol_event_t *out_event);
static bool decode_info(const uint8_t *payload, size_t length, uhf_protocol_event_t *out_event);
static void encode(uint8_t *out_report, uint8_t message_class, uint8_t message, size_t length);

esp_err_t uhf_protocol_init(uhf_protocol_t *parser, uhf_protocol_event_cb_t on_event, void *ctx) {
  if (parser == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(parser, 0, sizeof(*parser));
  parser->on_event = on_event;
  parser->ctx = ctx;
  ESP_LOGD(TAG, "Initialized bounded NRP stream decoder");
  return ESP_OK;
}

void uhf_protocol_reset(uhf_protocol_t *parser) {
  if (parser != NULL)
    parser->used = 0;
}

esp_err_t uhf_protocol_feed(uhf_protocol_t *parser, const uint8_t *data, size_t length) {
  if (parser == NULL || (data == NULL && length != 0))
    return ESP_ERR_INVALID_ARG;
  for (size_t i = 0; i < length; i++) {
    /* Padding is skipped only outside a frame; zero bytes inside payloads are meaningful. */
    if (parser->used == 0 && data[i] != FRAME_MARKER)
      continue;
    if (parser->used == sizeof(parser->frame)) {
      parser->malformed++;
      consume(parser, 1);
    }
    parser->frame[parser->used++] = data[i];
    process(parser);
  }
  return ESP_OK;
}

esp_err_t uhf_protocol_encode_inventory(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES],
                                        bool is_continuous) {
  if (out_report == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_report, 0, UHF_PROTOCOL_REPORT_BYTES);
  out_report[FRAME_HEADER_BYTES + INVENTORY_ANTENNA_OFFSET] = ANTENNA_ONE_MASK;
  out_report[FRAME_HEADER_BYTES + INVENTORY_MODE_OFFSET] = is_continuous ? 1 : 0;
  encode(out_report, CONTROL_RFID, MESSAGE_INVENTORY, INVENTORY_PAYLOAD_BYTES);
  return ESP_OK;
}

esp_err_t uhf_protocol_encode_stop(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES]) {
  if (out_report == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_report, 0, UHF_PROTOCOL_REPORT_BYTES);
  encode(out_report, CONTROL_RFID, MESSAGE_STOP, 0);
  return ESP_OK;
}

esp_err_t uhf_protocol_encode_reader_info(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES]) {
  if (out_report == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_report, 0, UHF_PROTOCOL_REPORT_BYTES);
  encode(out_report, CONTROL_APP, MESSAGE_READER_INFO, 0);
  return ESP_OK;
}

static uint16_t read_u16(const uint8_t *data) {
  return (uint16_t)(((uint16_t)data[0] << BITS_PER_BYTE) | data[1]);
}

static uint16_t crc16(const uint8_t *data, size_t length) {
  uint16_t crc = 0;
  for (size_t i = 0; i < length; i++) {
    crc ^= (uint16_t)data[i] << BITS_PER_BYTE;
    for (uint8_t bit = 0; bit < BITS_PER_BYTE; bit++)
      crc = (uint16_t)((crc << 1) ^ ((crc & CRC_TOP_BIT) != 0 ? CRC_POLYNOMIAL : 0));
  }
  return crc;
}

static void consume(uhf_protocol_t *parser, size_t length) {
  parser->used -= length;
  memmove(parser->frame, parser->frame + length, parser->used);
}

static void process(uhf_protocol_t *parser) {
  while (parser->used != 0) {
    if (parser->frame[0] != FRAME_MARKER) {
      consume(parser, 1);
      continue;
    }
    if (parser->used < FRAME_HEADER_BYTES)
      return;
    size_t payload_length = read_u16(parser->frame + FRAME_LENGTH_OFFSET);
    if (parser->frame[CONTROL_TYPE_OFFSET] != 0 ||
        parser->frame[CONTROL_VERSION_OFFSET] != CONTROL_VERSION ||
        (parser->frame[CONTROL_CLASS_OFFSET] & CONTROL_FLAGS_UNSUPPORTED) != 0 ||
        payload_length > UHF_PROTOCOL_PAYLOAD_BYTES) {
      parser->malformed++;
      consume(parser, 1);
      continue;
    }
    size_t frame_length = payload_length + FRAME_OVERHEAD_BYTES;
    if (parser->used < frame_length)
      return;
    size_t crc_offset = FRAME_HEADER_BYTES + payload_length;
    if (crc16(parser->frame + 1, crc_offset - 1) != read_u16(parser->frame + crc_offset)) {
      parser->crc_errors++;
      parser->malformed++;
      consume(parser, 1);
      continue;
    }
    parser->frames++;
    dispatch(parser, payload_length);
    consume(parser, frame_length);
  }
}

static void dispatch(uhf_protocol_t *parser, size_t length) {
  const uint8_t *payload = parser->frame + FRAME_HEADER_BYTES;
  uint8_t message_class = parser->frame[CONTROL_CLASS_OFFSET];
  uint8_t message = parser->frame[CONTROL_MESSAGE_OFFSET];
  uhf_protocol_event_t event = {0};
  bool is_valid = true;
  if (message_class == (CONTROL_UPLOAD | CONTROL_RFID) && message == MESSAGE_EPC) {
    event.type = UHF_PROTOCOL_EVENT_TAG;
    is_valid = decode_tag(payload, length, &event);
  } else if (message_class == (CONTROL_UPLOAD | CONTROL_RFID) && message == MESSAGE_END) {
    event.type = UHF_PROTOCOL_EVENT_END;
    is_valid = length == 1;
  } else if (message_class == CONTROL_RFID && message == MESSAGE_INVENTORY) {
    event.type = UHF_PROTOCOL_EVENT_INVENTORY_ACK;
    is_valid = length == 1;
  } else if (message_class == CONTROL_RFID && message == MESSAGE_STOP) {
    event.type = UHF_PROTOCOL_EVENT_STOP_ACK;
    is_valid = length == 1;
  } else if (message_class == CONTROL_APP && message == MESSAGE_READER_INFO) {
    event.type = UHF_PROTOCOL_EVENT_READER_INFO;
    is_valid = decode_info(payload, length, &event);
  } else {
    parser->unsupported++;
    return;
  }
  if (!is_valid) {
    parser->malformed++;
    return;
  }
  if (event.type == UHF_PROTOCOL_EVENT_END || event.type == UHF_PROTOCOL_EVENT_INVENTORY_ACK ||
      event.type == UHF_PROTOCOL_EVENT_STOP_ACK)
    event.status = payload[0];
  if (parser->on_event != NULL)
    parser->on_event(&event, parser->ctx);
}

static bool decode_tag(const uint8_t *payload, size_t length, uhf_protocol_event_t *out_event) {
  if (length < INTEGER_U16_BYTES)
    return false;
  size_t epc_length = read_u16(payload);
  if (epc_length == 0 || epc_length > UHF_PROTOCOL_EPC_BYTES ||
      epc_length + INTEGER_U16_BYTES + EPC_REQUIRED_TRAILER_BYTES > length)
    return false;
  for (size_t i = 0; i < epc_length; i++) {
    uint8_t value = payload[INTEGER_U16_BYTES + i];
    out_event->epc[i * INTEGER_U16_BYTES] = HEX_DIGITS[value >> NIBBLE_BITS];
    out_event->epc[i * INTEGER_U16_BYTES + 1] = HEX_DIGITS[value & NIBBLE_MASK];
  }
  size_t offset = INTEGER_U16_BYTES + epc_length;
  out_event->pc = read_u16(payload + offset);
  offset += INTEGER_U16_BYTES;
  out_event->antenna = payload[offset++];
  while (offset < length) {
    uint8_t pid = payload[offset++];
    size_t field_length;
    switch (pid) {
      case PID_RSSI:
      case PID_READ_STATUS:
      case PID_SUB_ANTENNA:
      case PID_PHASE:
        field_length = 1;
        break;
      case PID_TID:
      case PID_USER:
      case PID_RESERVED:
      case PID_EPC_DATA:
        if (length - offset < INTEGER_U16_BYTES)
          return false;
        field_length = read_u16(payload + offset);
        offset += INTEGER_U16_BYTES;
        break;
      case PID_UTC:
        field_length = INTEGER_U64_BYTES;
        break;
      case PID_FREQUENCY:
      case PID_UDP_SEQUENCE:
      case PID_ACK_SEQUENCE:
        field_length = INTEGER_U32_BYTES;
        break;
      case PID_LTU27:
      case PID_LTU31:
      case PID_TEMPERATURE:
      case PID_RSSI_DBM:
      case PID_TAG_CRC:
        field_length = INTEGER_U16_BYTES;
        break;
      default:
        /* An unknown optional PID has no universal length; retain only verified mandatory data. */
        return true;
    }
    if (field_length > length - offset)
      return false;
    if (pid == PID_RSSI) {
      out_event->has_rssi_raw = true;
      out_event->rssi_raw = payload[offset];
    } else if (pid == PID_READ_STATUS) {
      out_event->status = payload[offset];
    }
    offset += field_length;
  }
  return true;
}

static bool decode_info(const uint8_t *payload, size_t length, uhf_protocol_event_t *out_event) {
  if (length < INTEGER_U16_BYTES)
    return false;
  size_t serial_length = read_u16(payload);
  size_t offset = INTEGER_U16_BYTES + serial_length;
  if (serial_length == 0 || serial_length >= sizeof(out_event->serial) ||
      offset + INTEGER_U32_BYTES + INTEGER_U16_BYTES > length)
    return false;
  memcpy(out_event->serial, payload + INTEGER_U16_BYTES, serial_length);
  offset += INTEGER_U32_BYTES;
  size_t compile_length = read_u16(payload + offset);
  offset += INTEGER_U16_BYTES;
  return compile_length <= length - offset;
}

static void encode(uint8_t *out_report, uint8_t message_class, uint8_t message, size_t length) {
  out_report[0] = FRAME_MARKER;
  out_report[CONTROL_VERSION_OFFSET] = CONTROL_VERSION;
  out_report[CONTROL_CLASS_OFFSET] = message_class;
  out_report[CONTROL_MESSAGE_OFFSET] = message;
  out_report[FRAME_LENGTH_OFFSET] = (uint8_t)(length >> BITS_PER_BYTE);
  out_report[FRAME_LENGTH_OFFSET + 1] = (uint8_t)length;
  size_t crc_offset = FRAME_HEADER_BYTES + length;
  uint16_t crc = crc16(out_report + 1, crc_offset - 1);
  out_report[crc_offset] = (uint8_t)(crc >> BITS_PER_BYTE);
  out_report[crc_offset + 1] = (uint8_t)crc;
}
