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

#include "uhf_keyboard.h"

#include <string.h>

#define KEY_FIRST_LETTER   0x04U
#define KEY_LAST_LETTER    0x1DU
#define KEY_FIRST_DIGIT    0x1EU
#define KEY_LAST_DIGIT     0x27U
#define KEY_ENTER          0x28U
#define KEY_TAB            0x2BU
#define KEY_SPACE          0x2CU
#define KEY_FIRST_SYMBOL   0x2DU
#define KEY_LAST_SYMBOL    0x38U
#define KEY_KEYPAD_ENTER   0x58U
#define KEY_KEYPAD_FIRST   0x59U
#define KEY_KEYPAD_LAST    0x61U
#define KEY_KEYPAD_ZERO    0x62U
#define KEY_ERROR_LAST     0x03U
#define KEY_MODIFIER_SHIFT 0x22U
#define KEY_OFFSET         2U

/* Pure bounded decoder. Service code owns logging, time and user feedback. */
static char character(uint8_t key, bool shifted);
static bool contains(const uint8_t *keys, size_t count, uint8_t key);

void uhf_keyboard_init(uhf_keyboard_t *parser, uhf_keyboard_line_cb_t on_line, void *ctx) {
  if (parser == NULL)
    return;
  memset(parser, 0, sizeof(*parser));
  parser->on_line = on_line;
  parser->ctx = ctx;
}

void uhf_keyboard_reset(uhf_keyboard_t *parser, bool require_boundary) {
  if (parser == NULL)
    return;
  parser->used = 0;
  parser->text[0] = '\0';
  memset(parser->previous, 0, sizeof(parser->previous));
  parser->discard_until_delimiter = require_boundary;
}

void uhf_keyboard_feed(uhf_keyboard_t *parser, const uint8_t *report, size_t length) {
  if (parser == NULL || report == NULL)
    return;
  if (length != UHF_KEYBOARD_REPORT_BYTES || report[1] != 0 ||
      (report[0] & ~KEY_MODIFIER_SHIFT) != 0) {
    parser->malformed++;
    uhf_keyboard_reset(parser, true);
    return;
  }
  for (size_t i = KEY_OFFSET; i < UHF_KEYBOARD_REPORT_BYTES; i++) {
    uint8_t key = report[i];
    if (key != 0 && key <= KEY_ERROR_LAST) {
      parser->malformed++;
      uhf_keyboard_reset(parser, true);
      return;
    }
  }
  for (size_t i = KEY_OFFSET; i < UHF_KEYBOARD_REPORT_BYTES; i++) {
    uint8_t key = report[i];
    if (key == 0 || contains(parser->previous, UHF_KEYBOARD_KEYS, key) ||
        contains(report + KEY_OFFSET, i - KEY_OFFSET, key))
      continue;
    if (key == KEY_ENTER || key == KEY_TAB || key == KEY_KEYPAD_ENTER) {
      if (!parser->discard_until_delimiter && parser->used != 0 && parser->on_line != NULL) {
        parser->text[parser->used] = '\0';
        parser->on_line(parser->text, parser->ctx);
      }
      parser->used = 0;
      parser->discard_until_delimiter = false;
      continue;
    }
    char value = character(key, (report[0] & KEY_MODIFIER_SHIFT) != 0);
    if (value == '\0' || parser->used >= sizeof(parser->text) - 1U) {
      if (!parser->discard_until_delimiter)
        parser->malformed++;
      parser->used = 0;
      parser->discard_until_delimiter = true;
    } else if (!parser->discard_until_delimiter) {
      parser->text[parser->used++] = value;
    }
  }
  memcpy(parser->previous, report + KEY_OFFSET, sizeof(parser->previous));
}

static char character(uint8_t key, bool shifted) {
  static const char digits[] = "1234567890";
  static const char shifted_digits[] = "!@#$%^&*()";
  static const char plain_symbols[] = {
      '-', '=', '[', ']', '\\', '#', ';', '\'', '`', ',', '.', '/'};
  static const char shifted_symbols[] = {
      '_', '+', '{', '}', '|', '~', ':', '"', '~', '<', '>', '?'};
  if (key >= KEY_FIRST_LETTER && key <= KEY_LAST_LETTER)
    return (shifted ? 'A' : 'a') + key - KEY_FIRST_LETTER;
  if (key >= KEY_FIRST_DIGIT && key <= KEY_LAST_DIGIT)
    return shifted ? shifted_digits[key - KEY_FIRST_DIGIT] : digits[key - KEY_FIRST_DIGIT];
  if (key == KEY_SPACE)
    return ' ';
  if (key >= KEY_FIRST_SYMBOL && key <= KEY_LAST_SYMBOL)
    return shifted ? shifted_symbols[key - KEY_FIRST_SYMBOL]
                   : plain_symbols[key - KEY_FIRST_SYMBOL];
  if (key >= KEY_KEYPAD_FIRST && key <= KEY_KEYPAD_LAST)
    return '1' + key - KEY_KEYPAD_FIRST;
  if (key == KEY_KEYPAD_ZERO)
    return '0';
  return '\0';
}

static bool contains(const uint8_t *keys, size_t count, uint8_t key) {
  for (size_t i = 0; i < count; i++)
    if (keys[i] == key)
      return true;
  return false;
}
