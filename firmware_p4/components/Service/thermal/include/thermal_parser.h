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

#ifndef THERMAL_PARSER_H
#define THERMAL_PARSER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define THERMAL_PARSER_WIDTH         32U
#define THERMAL_PARSER_HEIGHT        24U
#define THERMAL_PARSER_PIXELS        (THERMAL_PARSER_WIDTH * THERMAL_PARSER_HEIGHT)
#define THERMAL_PARSER_PAYLOAD_BYTES 1538U
#define THERMAL_PARSER_FRAME_BYTES   1547U

typedef struct {
  uint16_t raw_pixels[THERMAL_PARSER_PIXELS];
  uint16_t raw_ambient;
} thermal_parser_frame_t;

/* The frame belongs to the parser and is valid only during the callback. */
typedef void (*thermal_parser_frame_cb_t)(const thermal_parser_frame_t *frame, void *ctx);

typedef struct {
  uint32_t valid_frames;
  uint32_t bad_headers;
  uint32_t bad_checksums;
  uint32_t bad_footers;
  uint32_t discarded_bytes;
} thermal_parser_stats_t;

/* Caller owns storage. Use PSRAM for this bulk state in firmware. Not reentrant. */
typedef struct {
  uint8_t bytes[THERMAL_PARSER_FRAME_BYTES];
  size_t used;
  thermal_parser_frame_t frame;
  thermal_parser_stats_t stats;
  thermal_parser_frame_cb_t on_frame;
  void *ctx;
} thermal_parser_t;

void thermal_parser_init(thermal_parser_t *parser, thermal_parser_frame_cb_t on_frame, void *ctx);
void thermal_parser_reset(thermal_parser_t *parser);
void thermal_parser_feed(thermal_parser_t *parser, const uint8_t *data, size_t length);

#ifdef __cplusplus
}
#endif
#endif
