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

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_FRAMES 5U
#define FIXTURE_BYTES (FIXTURE_FRAMES * THERMAL_PARSER_FRAME_BYTES)

static thermal_parser_t s_parser;
static uint8_t s_fixture[FIXTURE_BYTES];
static uint8_t s_work[THERMAL_PARSER_FRAME_BYTES * 3U];
static uint32_t s_calls;
static thermal_parser_frame_t s_frame;

static void received(const thermal_parser_frame_t *frame, void *ctx) {
  assert(ctx == &s_calls);
  s_calls++;
  s_frame = *frame;
}

static void restart(void) {
  s_calls = 0;
  thermal_parser_init(&s_parser, received, &s_calls);
}

static void check_first(void) {
  assert(s_calls == 1);
  assert(s_parser.stats.valid_frames == 1);
  assert(s_frame.raw_pixels[0] == 2125);
  assert(s_frame.raw_pixels[1] == 2108);
  assert(s_frame.raw_pixels[767] == 2151);
  assert(s_frame.raw_ambient == 3930);
}

static void repair_sum(uint8_t *frame) {
  uint16_t sum = 0;
  for (size_t i = 0; i < THERMAL_PARSER_FRAME_BYTES - 4U; i++)
    sum = (uint16_t)(sum + frame[i]);
  frame[THERMAL_PARSER_FRAME_BYTES - 4U] = (uint8_t)(sum >> 8U);
  frame[THERMAL_PARSER_FRAME_BYTES - 3U] = (uint8_t)sum;
}

int main(int argc, char **argv) {
  assert(argc == 2);
  FILE *fp = fopen(argv[1], "rb");
  assert(fp != NULL);
  assert(fread(s_fixture, 1, sizeof(s_fixture), fp) == sizeof(s_fixture));
  assert(fclose(fp) == 0);

  restart();
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();

  restart();
  for (size_t i = 0; i < sizeof(s_fixture); i++)
    thermal_parser_feed(&s_parser, s_fixture + i, 1);
  assert(s_calls == FIXTURE_FRAMES);
  assert(s_parser.used == 0);
  assert(s_parser.stats.bad_checksums == 0);
  assert(s_parser.stats.bad_footers == 0);
  assert(s_parser.stats.bad_headers == 0);
  assert(s_frame.raw_ambient == 3950);

  const size_t chunks[] = {2, 3, 5, 64, 127, 512, 1546, 1547, 1548};
  for (size_t c = 0; c < sizeof(chunks) / sizeof(chunks[0]); c++) {
    restart();
    for (size_t i = 0; i < sizeof(s_fixture);) {
      size_t length = sizeof(s_fixture) - i;
      if (length > chunks[c])
        length = chunks[c];
      thermal_parser_feed(&s_parser, s_fixture + i, length);
      i += length;
    }
    assert(s_calls == FIXTURE_FRAMES);
  }

  restart();
  memcpy(s_work, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  s_work[100] ^= 0x80;
  thermal_parser_feed(&s_parser, s_work, THERMAL_PARSER_FRAME_BYTES);
  assert(s_calls == 0 && s_parser.stats.bad_checksums == 1);
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();

  restart();
  memcpy(s_work, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  s_work[THERMAL_PARSER_FRAME_BYTES - 1] = 0;
  thermal_parser_feed(&s_parser, s_work, THERMAL_PARSER_FRAME_BYTES);
  assert(s_calls == 0 && s_parser.stats.bad_footers == 1);
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();

  restart();
  const uint8_t invalid_header[] = {0x5a, 0x5a, 0x33, 0xff, 0xff};
  thermal_parser_feed(&s_parser, invalid_header, sizeof(invalid_header));
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();
  assert(s_parser.stats.bad_headers == 1);

  restart();
  memcpy(s_work, s_fixture, 100);
  memcpy(s_work + 100, s_fixture + 101, THERMAL_PARSER_FRAME_BYTES - 101);
  memcpy(s_work + THERMAL_PARSER_FRAME_BYTES - 1, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  thermal_parser_feed(&s_parser, s_work, THERMAL_PARSER_FRAME_BYTES * 2 - 1);
  check_first();

  restart();
  memcpy(s_work, s_fixture, 100);
  s_work[100] = 0x71;
  memcpy(s_work + 101, s_fixture + 100, THERMAL_PARSER_FRAME_BYTES - 100);
  memcpy(s_work + THERMAL_PARSER_FRAME_BYTES + 1, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  thermal_parser_feed(&s_parser, s_work, THERMAL_PARSER_FRAME_BYTES * 2 + 1);
  check_first();

  restart();
  memcpy(s_work, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  memcpy(s_work + 100, s_fixture, 5);
  repair_sum(s_work);
  thermal_parser_feed(&s_parser, s_work, THERMAL_PARSER_FRAME_BYTES);
  assert(s_calls == 1);
  assert(s_parser.used == 0);

  restart();
  const uint8_t overlap[] = {0, 0x5a, 0x5a, 0x5a};
  thermal_parser_feed(&s_parser, overlap, sizeof(overlap));
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();

  restart();
  thermal_parser_feed(&s_parser, s_fixture, 100);
  thermal_parser_reset(&s_parser);
  assert(s_parser.used == 0 && s_parser.stats.discarded_bytes == 100);
  thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
  check_first();

  restart();
  uint32_t random_state = 1;
  for (size_t round = 0; round < 1000; round++) {
    for (size_t i = 0; i < sizeof(s_work); i++) {
      random_state = random_state * 1664525U + 1013904223U;
      s_work[i] = (uint8_t)(random_state >> 24U);
    }
    thermal_parser_feed(&s_parser, s_work, sizeof(s_work));
    thermal_parser_feed(&s_parser, s_fixture, THERMAL_PARSER_FRAME_BYTES);
    assert(s_calls == round + 1);
    assert(s_parser.used < THERMAL_PARSER_FRAME_BYTES);
  }
  thermal_parser_feed(NULL, s_fixture, sizeof(s_fixture));
  thermal_parser_feed(&s_parser, NULL, 1);
  thermal_parser_reset(NULL);
  thermal_parser_init(NULL, NULL, NULL);
  return 0;
}
