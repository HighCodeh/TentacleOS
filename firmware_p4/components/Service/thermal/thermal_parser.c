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

#include "thermal_parser.h"

#include <stdbool.h>
#include <string.h>

#define FRAME_HEADER_BYTE     0x5AU
#define FRAME_TYPE            0x33U
#define FRAME_FOOTER_BYTE     0xA5U
#define FRAME_TYPE_OFFSET     2U
#define FRAME_LENGTH_OFFSET   3U
#define FRAME_PAYLOAD_OFFSET  5U
#define FRAME_AMBIENT_OFFSET  (FRAME_PAYLOAD_OFFSET + THERMAL_PARSER_PIXELS * 2U)
#define FRAME_CHECKSUM_OFFSET (FRAME_PAYLOAD_OFFSET + THERMAL_PARSER_PAYLOAD_BYTES)
#define FRAME_FOOTER_OFFSET   (FRAME_CHECKSUM_OFFSET + 2U)
#define WORD_HIGH_SHIFT       8U

/* Host-testable wire parser; the service owns logging and user feedback. */
static uint16_t read_be16(const uint8_t *data);
static bool is_header_valid(const uint8_t *data);
static void resync(thermal_parser_t *parser);
static void finish_frame(thermal_parser_t *parser);

void thermal_parser_init(thermal_parser_t *parser, thermal_parser_frame_cb_t on_frame, void *ctx) {
  if (parser == NULL)
    return;
  memset(parser, 0, sizeof(*parser));
  parser->on_frame = on_frame;
  parser->ctx = ctx;
}

void thermal_parser_reset(thermal_parser_t *parser) {
  if (parser == NULL)
    return;
  parser->stats.discarded_bytes += (uint32_t)parser->used;
  parser->used = 0;
}

void thermal_parser_feed(thermal_parser_t *parser, const uint8_t *data, size_t length) {
  if (parser == NULL || data == NULL)
    return;
  for (size_t i = 0; i < length; i++) {
    if (parser->used == 0 && data[i] != FRAME_HEADER_BYTE) {
      parser->stats.discarded_bytes++;
      continue;
    }
    parser->bytes[parser->used++] = data[i];
    if (parser->used == 2U && parser->bytes[1] != FRAME_HEADER_BYTE) {
      resync(parser);
      continue;
    }
    if (parser->used == FRAME_PAYLOAD_OFFSET && !is_header_valid(parser->bytes)) {
      parser->stats.bad_headers++;
      resync(parser);
      continue;
    }
    if (parser->used == THERMAL_PARSER_FRAME_BYTES)
      finish_frame(parser);
  }
}

static uint16_t read_be16(const uint8_t *data) {
  return (uint16_t)(((uint16_t)data[0] << WORD_HIGH_SHIFT) | data[1]);
}

static bool is_header_valid(const uint8_t *data) {
  return data[0] == FRAME_HEADER_BYTE && data[1] == FRAME_HEADER_BYTE &&
         data[FRAME_TYPE_OFFSET] == FRAME_TYPE &&
         read_be16(data + FRAME_LENGTH_OFFSET) == THERMAL_PARSER_PAYLOAD_BYTES;
}

static void resync(thermal_parser_t *parser) {
  for (size_t i = 1; i < parser->used; i++) {
    if (parser->bytes[i] != FRAME_HEADER_BYTE)
      continue;
    size_t remaining = parser->used - i;
    if (remaining > 1 && parser->bytes[i + 1] != FRAME_HEADER_BYTE)
      continue;
    if (remaining >= FRAME_PAYLOAD_OFFSET && !is_header_valid(parser->bytes + i))
      continue;
    memmove(parser->bytes, parser->bytes + i, remaining);
    parser->stats.discarded_bytes += (uint32_t)i;
    parser->used = remaining;
    return;
  }
  parser->stats.discarded_bytes += (uint32_t)parser->used;
  parser->used = 0;
}

static void finish_frame(thermal_parser_t *parser) {
  if (parser->bytes[FRAME_FOOTER_OFFSET] != FRAME_FOOTER_BYTE ||
      parser->bytes[FRAME_FOOTER_OFFSET + 1] != FRAME_FOOTER_BYTE) {
    parser->stats.bad_footers++;
    resync(parser);
    return;
  }
  uint16_t sum = 0;
  for (size_t i = 0; i < FRAME_CHECKSUM_OFFSET; i++)
    sum = (uint16_t)(sum + parser->bytes[i]);
  if (sum != read_be16(parser->bytes + FRAME_CHECKSUM_OFFSET)) {
    parser->stats.bad_checksums++;
    resync(parser);
    return;
  }
  for (size_t i = 0; i < THERMAL_PARSER_PIXELS; i++)
    parser->frame.raw_pixels[i] = read_be16(parser->bytes + FRAME_PAYLOAD_OFFSET + i * 2U);
  parser->frame.raw_ambient = read_be16(parser->bytes + FRAME_AMBIENT_OFFSET);
  parser->stats.valid_frames++;
  parser->used = 0;
  if (parser->on_frame != NULL)
    parser->on_frame(&parser->frame, parser->ctx);
}
