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

#ifndef UHF_PROTOCOL_H
#define UHF_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UHF_PROTOCOL_REPORT_BYTES   64U
#define UHF_PROTOCOL_PAYLOAD_BYTES  1024U
#define UHF_PROTOCOL_FRAME_BYTES    (UHF_PROTOCOL_PAYLOAD_BYTES + 9U)
#define UHF_PROTOCOL_EPC_BYTES      64U
#define UHF_PROTOCOL_EPC_TEXT_BYTES (UHF_PROTOCOL_EPC_BYTES * 2U + 1U)
#define UHF_PROTOCOL_SERIAL_BYTES   65U

typedef enum {
  UHF_PROTOCOL_EVENT_TAG = 0,
  UHF_PROTOCOL_EVENT_INVENTORY_ACK,
  UHF_PROTOCOL_EVENT_STOP_ACK,
  UHF_PROTOCOL_EVENT_END,
  UHF_PROTOCOL_EVENT_READER_INFO,
  UHF_PROTOCOL_EVENT_COUNT
} uhf_protocol_event_type_t;

typedef struct {
  uhf_protocol_event_type_t type;
  uint8_t status;
  uint8_t antenna;
  uint16_t pc;
  bool has_rssi_raw;
  uint8_t rssi_raw;
  char epc[UHF_PROTOCOL_EPC_TEXT_BYTES];
  char serial[UHF_PROTOCOL_SERIAL_BYTES];
} uhf_protocol_event_t;

/* Events are borrowed during the callback; copy retained data. Do not feed/reset in a callback. */
typedef void (*uhf_protocol_event_cb_t)(const uhf_protocol_event_t *event, void *ctx);

/* Caller owns storage and serializes feed/reset. Reset after loss, disconnect or a new session. */
typedef struct {
  uint8_t frame[UHF_PROTOCOL_FRAME_BYTES];
  size_t used;
  uint32_t frames;
  uint32_t malformed;
  uint32_t crc_errors;
  uint32_t unsupported;
  uhf_protocol_event_cb_t on_event;
  void *ctx;
} uhf_protocol_t;

esp_err_t uhf_protocol_init(uhf_protocol_t *parser, uhf_protocol_event_cb_t on_event, void *ctx);
void uhf_protocol_reset(uhf_protocol_t *parser);
esp_err_t uhf_protocol_feed(uhf_protocol_t *parser, const uint8_t *data, size_t length);

/* Complete 64-byte HID payloads: no report-ID byte, and no tag-modifying operations. */
esp_err_t uhf_protocol_encode_inventory(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES],
                                        bool is_continuous);
esp_err_t uhf_protocol_encode_stop(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES]);
esp_err_t uhf_protocol_encode_reader_info(uint8_t out_report[UHF_PROTOCOL_REPORT_BYTES]);

#ifdef __cplusplus
}
#endif

#endif
