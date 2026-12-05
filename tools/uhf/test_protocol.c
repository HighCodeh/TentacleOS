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

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define TEST_FRAME_BYTES 2048U
#define TEST_EVENT_BYTES 32U
#define FRAME_HEADER_BYTES 7U
#define FRAME_OVERHEAD_BYTES 9U
#define CAPTURE_FRAME_COUNT 11U
#define EXPECTED_TAG_READS 3U
#define EXPECTED_PC 0x3000U
#define EXPECTED_RSSI_FIRST 101U
#define TEST_FUZZ_ITERATIONS 10000U

static const char *TAG = "UHF_PROTOCOL_TEST";
static const char *CAPTURE_FRAMES[] = {
    "5a00010100002800144e41373030303030303234303731354130313635000003c8000c4a756e2032392032303233009e21",
    "5a0001021000010029b5",
    "5a000112000018000ce2806a960000501f15191a78300001016508000df7324ea3",
    "5a0001120100010040fc",
    "5a0001021000010029b5",
    "5a000112000018000ce2806a960000501f15191a78300001016408000df7320b03",
    "5a0001120100010040fc",
    "5a0001021000010029b5",
    "5a000112000018000ce2806a960000501f15191a78300001016608000df7328043",
    "5a0001120100010040fc",
    "5a000102ff00010079b1",
};
static const char EXPECTED_EPC[] = "E2806A960000501F15191A78";

typedef struct {
  size_t count;
  uhf_protocol_event_t events[TEST_EVENT_BYTES];
} uhf_protocol_test_events_t;

static size_t unhex(const char *text, uint8_t *out_data) {
  size_t length = strlen(text) / 2U;
  for (size_t i = 0; i < length; i++) {
    char pair[3] = {text[i * 2U], text[i * 2U + 1U], 0};
    out_data[i] = (uint8_t)strtoul(pair, NULL, 16);
  }
  return length;
}

static void record(const uhf_protocol_event_t *event, void *ctx) {
  uhf_protocol_test_events_t *events = ctx;
  assert(events->count < TEST_EVENT_BYTES);
  events->events[events->count++] = *event;
}

static void check_encoded(const uint8_t *report, const char *expected) {
  uint8_t frame[UHF_PROTOCOL_REPORT_BYTES] = {0};
  unhex(expected, frame);
  assert(memcmp(frame, report, sizeof(frame)) == 0);
}

/* Independent bit-by-bit reference, also used to create malformed-payload/valid-CRC fixtures. */
static size_t finish_frame(uint8_t *frame, size_t payload_length) {
  frame[5] = (uint8_t)(payload_length >> 8U);
  frame[6] = (uint8_t)payload_length;
  uint16_t crc = 0;
  for (size_t i = 1; i < FRAME_HEADER_BYTES + payload_length; i++) {
    for (unsigned bit = 0; bit < 8U; bit++) {
      bool top = (crc & 0x8000U) != 0;
      bool input = (frame[i] & (0x80U >> bit)) != 0;
      crc = (uint16_t)(crc << 1U);
      if (top != input)
        crc ^= 0x1021U;
    }
  }
  frame[FRAME_HEADER_BYTES + payload_length] = (uint8_t)(crc >> 8U);
  frame[FRAME_HEADER_BYTES + payload_length + 1U] = (uint8_t)crc;
  return FRAME_OVERHEAD_BYTES + payload_length;
}

static void test_builders(void) {
  uint8_t report[UHF_PROTOCOL_REPORT_BYTES];
  assert(uhf_protocol_encode_inventory(report, false) == ESP_OK);
  check_encoded(report, "5A0001021000050000000100E4A6");
  assert(uhf_protocol_encode_inventory(report, true) == ESP_OK);
  check_encoded(report, "5A0001021000050000000101F487");
  assert(uhf_protocol_encode_stop(report) == ESP_OK);
  check_encoded(report, "5A000102FF0000885A");
  assert(uhf_protocol_encode_reader_info(report) == ESP_OK);
  check_encoded(report, "5A000101000000DCE5");
  assert(uhf_protocol_encode_reader_info(NULL) == ESP_ERR_INVALID_ARG);
  assert(uhf_protocol_encode_stop(NULL) == ESP_ERR_INVALID_ARG);
  assert(uhf_protocol_encode_inventory(NULL, false) == ESP_ERR_INVALID_ARG);
}

static void test_capture(void) {
  /* Actual NA7 capture, 2026-12-03: info, three one-shot scans, stop; each USB report is 64 bytes. */
  uhf_protocol_t parser;
  uhf_protocol_test_events_t events = {0};
  assert(uhf_protocol_init(&parser, record, &events) == ESP_OK);
  for (size_t i = 0; i < CAPTURE_FRAME_COUNT; i++) {
    uint8_t report[UHF_PROTOCOL_REPORT_BYTES] = {0};
    unhex(CAPTURE_FRAMES[i], report);
    assert(uhf_protocol_feed(&parser, report, sizeof(report)) == ESP_OK);
  }
  assert(parser.frames == CAPTURE_FRAME_COUNT && parser.malformed == 0 && parser.used == 0);
  assert(events.count == CAPTURE_FRAME_COUNT);
  assert(events.events[0].type == UHF_PROTOCOL_EVENT_READER_INFO);
  assert(strcmp(events.events[0].serial, "NA7000000240715A0165") == 0);
  size_t tag_reads = 0;
  for (size_t i = 0; i < events.count; i++) {
    const uhf_protocol_event_t *event = &events.events[i];
    assert(event->status == 0);
    if (event->type == UHF_PROTOCOL_EVENT_TAG) {
      assert(strcmp(event->epc, EXPECTED_EPC) == 0);
      assert(event->pc == EXPECTED_PC && event->antenna == 1 && event->has_rssi_raw);
      tag_reads++;
    }
  }
  assert(tag_reads == EXPECTED_TAG_READS);
  assert(events.events[2].rssi_raw == EXPECTED_RSSI_FIRST);
  assert(events.events[events.count - 1].type == UHF_PROTOCOL_EVENT_STOP_ACK);
}

static void test_fragmentation(void) {
  uint8_t frame[TEST_FRAME_BYTES];
  size_t length = unhex(CAPTURE_FRAMES[2], frame);
  for (size_t split = 0; split <= length; split++) {
    uhf_protocol_t parser;
    uhf_protocol_test_events_t events = {0};
    assert(uhf_protocol_init(&parser, record, &events) == ESP_OK);
    assert(uhf_protocol_feed(&parser, frame, split) == ESP_OK);
    assert(uhf_protocol_feed(&parser, frame + split, length - split) == ESP_OK);
    assert(events.count == 1 && strcmp(events.events[0].epc, EXPECTED_EPC) == 0);
    assert(parser.used == 0 && parser.malformed == 0);
  }
  /* Maximum EPC spans reports and contains zeros plus the header marker inside its data. */
  memset(frame, 0, sizeof(frame));
  unhex("5a000112000000", frame);
  frame[8] = UHF_PROTOCOL_EPC_BYTES;
  frame[9] = 0x5a;
  frame[9 + UHF_PROTOCOL_EPC_BYTES + 2] = 1;
  length = finish_frame(frame, UHF_PROTOCOL_EPC_BYTES + 5U);
  uhf_protocol_t parser;
  uhf_protocol_test_events_t events = {0};
  assert(uhf_protocol_init(&parser, record, &events) == ESP_OK);
  assert(uhf_protocol_feed(&parser, frame, UHF_PROTOCOL_REPORT_BYTES) == ESP_OK);
  assert(events.count == 0 && parser.used == UHF_PROTOCOL_REPORT_BYTES);
  assert(uhf_protocol_feed(&parser, frame + UHF_PROTOCOL_REPORT_BYTES,
                           length - UHF_PROTOCOL_REPORT_BYTES) == ESP_OK);
  assert(events.count == 1);
  assert(strlen(events.events[0].epc) == UHF_PROTOCOL_EPC_BYTES * 2U);
  assert(strncmp(events.events[0].epc, "5A00", 4) == 0);
  /* Two frames packed together remain distinct events. */
  length = unhex(CAPTURE_FRAMES[1], frame);
  length += unhex(CAPTURE_FRAMES[3], frame + length);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 3 && events.events[2].type == UHF_PROTOCOL_EVENT_END);
}

static void test_rejection_and_recovery(void) {
  uhf_protocol_t parser;
  uhf_protocol_test_events_t events = {0};
  uint8_t frame[TEST_FRAME_BYTES] = {0};
  assert(uhf_protocol_init(&parser, record, &events) == ESP_OK);
  size_t length = unhex(CAPTURE_FRAMES[2], frame);
  frame[length - 1] ^= 1;
  length += unhex(CAPTURE_FRAMES[2], frame + length);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 1 && parser.crc_errors == 1 && parser.malformed == 1);
  /* Oversized length and RS485 framing are rejected, then the next valid USB frame is accepted. */
  length = unhex("5a00011200ffff5a00013200000100", frame);
  length += unhex(CAPTURE_FRAMES[3], frame + length);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 2 && parser.malformed == 3);
  /* A valid CRC cannot make an EPC over the configured bound acceptable. */
  memset(frame, 0, sizeof(frame));
  unhex("5a000112000000", frame);
  frame[8] = UHF_PROTOCOL_EPC_BYTES + 1U;
  length = finish_frame(frame, UHF_PROTOCOL_EPC_BYTES + 6U);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 2 && parser.malformed == 4);
  /* Known optional fields must be complete, even when the frame CRC is valid. */
  length = unhex(CAPTURE_FRAMES[2], frame);
  frame[FRAME_HEADER_BYTES + 17] = 3;
  frame[FRAME_HEADER_BYTES + 18] = 0xff;
  frame[FRAME_HEADER_BYTES + 19] = 0xff;
  length = finish_frame(frame, 24);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 2 && parser.malformed == 5);
  /* Reset prevents a discarded session's partial EPC from crossing the session boundary. */
  length = unhex(CAPTURE_FRAMES[2], frame);
  assert(uhf_protocol_feed(&parser, frame, 12) == ESP_OK);
  uhf_protocol_reset(&parser);
  assert(uhf_protocol_feed(&parser, frame + 12, length - 12) == ESP_OK);
  assert(events.count == 2);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 3);
  /* Error replies retain their status instead of being mistaken for successful ACKs. */
  unhex("5a00010210000006", frame);
  length = finish_frame(frame, 1);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 4 && events.events[3].status == 6);
  length = finish_frame(frame, 0);
  assert(uhf_protocol_feed(&parser, frame, length) == ESP_OK);
  assert(events.count == 4 && parser.malformed == 6);
}

static void test_bounded_input(void) {
  uhf_protocol_t parser;
  uint8_t bytes[UHF_PROTOCOL_REPORT_BYTES];
  uint32_t random_state = 1;
  assert(uhf_protocol_init(&parser, NULL, NULL) == ESP_OK);
  for (size_t i = 0; i < TEST_FUZZ_ITERATIONS; i++) {
    for (size_t j = 0; j < sizeof(bytes); j++) {
      random_state = random_state * 1664525U + 1013904223U;
      bytes[j] = (uint8_t)(random_state >> 24U);
    }
    assert(uhf_protocol_feed(&parser, bytes, sizeof(bytes)) == ESP_OK);
    assert(parser.used <= sizeof(parser.frame));
  }
  assert(uhf_protocol_feed(NULL, bytes, sizeof(bytes)) == ESP_ERR_INVALID_ARG);
  assert(uhf_protocol_feed(&parser, NULL, 1) == ESP_ERR_INVALID_ARG);
  assert(uhf_protocol_feed(&parser, NULL, 0) == ESP_OK);
  assert(uhf_protocol_init(NULL, NULL, NULL) == ESP_ERR_INVALID_ARG);
  uhf_protocol_reset(NULL);
}

int main(void) {
  (void)TAG;
  test_builders();
  test_capture();
  test_fragmentation();
  test_rejection_and_recovery();
  test_bounded_input();
  return 0;
}
