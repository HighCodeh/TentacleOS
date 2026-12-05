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

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uhf_keyboard.h"

static char lines[8][UHF_KEYBOARD_TEXT_BYTES];
static unsigned count;
static void line(const char *text, void *ctx) {
  (void)ctx;
  assert(count < 8);
  snprintf(lines[count++], sizeof(lines[0]), "%s", text);
}
static void key(uhf_keyboard_t *parser, uint8_t code, uint8_t modifier) {
  uint8_t report[8] = {modifier, 0, code};
  uhf_keyboard_feed(parser, report, sizeof(report));
  uhf_keyboard_feed(parser, report, sizeof(report));
  memset(report, 0, sizeof(report));
  uhf_keyboard_feed(parser, report, sizeof(report));
}
int main(void) {
  uhf_keyboard_t parser;
  uhf_keyboard_init(&parser, line, NULL);
  key(&parser, 0x08, 2); key(&parser, 0x20, 0); key(&parser, 0x27, 0); key(&parser, 0x28, 0);
  assert(count == 1 && strcmp(lines[0], "E30") == 0);
  key(&parser, 0x28, 0); assert(count == 1);
  key(&parser, 0x04, 0); uhf_keyboard_reset(&parser, true);
  key(&parser, 0x05, 0); key(&parser, 0x28, 0); assert(count == 1);
  key(&parser, 0x06, 0); key(&parser, 0x2b, 0);
  assert(count == 2 && strcmp(lines[1], "c") == 0);
  uint8_t rollover[8] = {0, 0, 1, 1, 1, 1, 1, 1};
  uhf_keyboard_feed(&parser, rollover, sizeof(rollover));
  key(&parser, 0x07, 0); key(&parser, 0x28, 0); assert(count == 2 && parser.malformed == 1);
  key(&parser, 0x08, 1); key(&parser, 0x28, 0); assert(count == 2 && parser.malformed == 3);
  for (unsigned i = 0; i < UHF_KEYBOARD_TEXT_BYTES; i++) key(&parser, 0x04, 0);
  key(&parser, 0x28, 0); assert(count == 2 && parser.malformed == 4);
  for (unsigned i = 0; i < UHF_KEYBOARD_TEXT_BYTES - 1; i++) key(&parser, 0x05, 0);
  key(&parser, 0x28, 0); assert(count == 3 && strlen(lines[2]) == 128);
  uint8_t multi[8] = {0,0,0x04,0x04,0x05};
  uhf_keyboard_feed(&parser, multi, sizeof(multi));
  memset(multi, 0, sizeof(multi)); uhf_keyboard_feed(&parser, multi, sizeof(multi));
  key(&parser, 0x28, 0); assert(count == 4 && strcmp(lines[3], "ab") == 0);
  key(&parser, 0x59, 0); key(&parser, 0x62, 0); key(&parser, 0x58, 0);
  assert(count == 5 && strcmp(lines[4], "10") == 0);
  uhf_keyboard_feed(&parser, multi, 7); assert(parser.malformed == 5);
  puts("UHF keyboard decoder assertions passed");
  return 0;
}
