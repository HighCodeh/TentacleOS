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

#ifndef UHF_KEYBOARD_H
#define UHF_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UHF_KEYBOARD_TEXT_BYTES   129U
#define UHF_KEYBOARD_REPORT_BYTES 8U
#define UHF_KEYBOARD_KEYS         6U

typedef void (*uhf_keyboard_line_cb_t)(const char *text, void *ctx);
typedef struct {
  char text[UHF_KEYBOARD_TEXT_BYTES];
  uint8_t previous[UHF_KEYBOARD_KEYS];
  size_t used;
  uint32_t malformed;
  bool discard_until_delimiter;
  uhf_keyboard_line_cb_t on_line;
  void *ctx;
} uhf_keyboard_t;

void uhf_keyboard_init(uhf_keyboard_t *parser, uhf_keyboard_line_cb_t on_line, void *ctx);
void uhf_keyboard_reset(uhf_keyboard_t *parser, bool require_boundary);
void uhf_keyboard_feed(uhf_keyboard_t *parser, const uint8_t *report, size_t length);
#ifdef __cplusplus
}
#endif
#endif
