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

#include "subghz_fields.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "subghz_workspace.h"

#define STRING_INITIAL_SIZE 128U
#define TEXT_CAPACITY       8192U
#define FIELD_NUMBER_SIZE   64U

static const char *TAG __attribute__((unused)) = "SUBGHZ_FIELDS";

static void string_reserve(subghz_text_t *s, size_t size) {
  if (size > TEXT_CAPACITY)
    subghz_workspace_fault();
  if (size <= s->capacity)
    return;
  char *text = subghz_workspace_alloc(size);
  if (s->text != NULL)
    memcpy(text, s->text, strlen(s->text) + 1);
  s->text = text;
  s->capacity = size;
}

subghz_text_t *subghz_text_alloc(void) {
  subghz_text_t *s = subghz_workspace_alloc(sizeof(*s));
  string_reserve(s, STRING_INITIAL_SIZE);
  return s;
}

static void text_copy(subghz_text_t *s, const char *value, size_t n) {
  string_reserve(s, n + 1);
  memmove(s->text, value, n);
  s->text[n] = 0;
}

void subghz_text_set_n(subghz_text_t *s, const subghz_text_t *value, size_t start, size_t n) {
  size_t length = strlen(value->text);
  if (start > length || n > length - start)
    subghz_workspace_fault();
  text_copy(s, value->text + start, n);
}

void subghz_text_cat(subghz_text_t *s, const char *value) {
  size_t length = strlen(s->text), extra = strlen(value);
  string_reserve(s, length + extra + 1);
  memcpy(s->text + length, value, extra + 1);
}

static void string_vprintf(subghz_text_t *s, size_t offset, const char *format, va_list args) {
  va_list copy;
  va_copy(copy, args);
  int count = vsnprintf(NULL, 0, format, copy);
  va_end(copy);
  if (count < 0)
    subghz_workspace_fault();
  string_reserve(s, offset + (size_t)count + 1);
  vsnprintf(s->text + offset, s->capacity - offset, format, args);
}

void subghz_text_printf(subghz_text_t *s, const char *format, ...) {
  va_list args;
  va_start(args, format);
  string_vprintf(s, 0, format, args);
  va_end(args);
}

void subghz_text_cat_printf(subghz_text_t *s, const char *format, ...) {
  va_list args;
  va_start(args, format);
  string_vprintf(s, strlen(s->text), format, args);
  va_end(args);
}

void subghz_text_trim(subghz_text_t *s) {
  char *begin = s->text;
  while (isspace((unsigned char)*begin))
    ++begin;
  size_t count = strlen(begin);
  while (count && isspace((unsigned char)begin[count - 1]))
    --count;
  memmove(s->text, begin, count);
  s->text[count] = 0;
}

bool subghz_fields_rewind(subghz_fields_t *f) {
  f->cursor = 0;
  return !f->failed;
}

static const char *find_value(subghz_fields_t *f, const char *key) {
  size_t key_len = strlen(key), length = strlen(f->text);
  for (size_t offset = f->cursor; offset < length;) {
    const char *line = f->text + offset;
    const char *end = strchr(line, '\n');
    size_t next = end ? (size_t)(end - f->text) + 1 : length;
    if (strncmp(line, key, key_len) == 0 && line[key_len] == ':') {
      f->cursor = next;
      const char *value = line + key_len + 1;
      while (*value == ' ' || *value == '\t')
        ++value;
      return value;
    }
    offset = next;
  }
  return NULL;
}

static bool write_value(subghz_fields_t *f, const char *key, const char *value, bool update) {
  if (f->failed || strchr(key, '\n') || strchr(value, '\n') || strchr(value, '\r'))
    return false;
  size_t length = strlen(f->text), start = length, end = length, key_len = strlen(key);
  if (update) {
    for (size_t offset = 0; offset < length;) {
      char *line = f->text + offset;
      char *next = strchr(line, '\n');
      size_t following = next ? (size_t)(next - f->text) + 1 : length;
      if (strncmp(line, key, key_len) == 0 && line[key_len] == ':') {
        start = offset;
        end = following;
        break;
      }
      offset = following;
    }
  }
  size_t entry_size = key_len + strlen(value) + 3;
  if (entry_size >= sizeof(f->text) || length - (end - start) >= sizeof(f->text) - entry_size) {
    f->failed = true;
    return false;
  }
  memmove(f->text + start + entry_size, f->text + end, length - end + 1);
  memcpy(f->text + start, key, key_len);
  f->text[start + key_len] = ':';
  f->text[start + key_len + 1] = ' ';
  memcpy(f->text + start + key_len + 2, value, strlen(value));
  f->text[start + entry_size - 1] = '\n';
  f->cursor = 0;
  return true;
}

bool subghz_fields_read_string(subghz_fields_t *f, const char *key, subghz_text_t *s) {
  const char *v = find_value(f, key);
  if (!v)
    return false;
  text_copy(s, v, strcspn(v, "\r\n"));
  return true;
}

bool subghz_fields_write_string(subghz_fields_t *f, const char *key, const char *s) {
  return write_value(f, key, s, false);
}

bool subghz_fields_update_string(subghz_fields_t *f, const char *key, const char *s) {
  return write_value(f, key, s, true);
}

static bool
read_numbers(subghz_fields_t *f, const char *key, void *data, size_t count, bool is_hex) {
  const char *v = find_value(f, key);
  if (!v || !data || count == 0)
    return false;
  for (size_t i = 0; i < count; i++) {
    while (*v == ' ' || *v == '\t')
      ++v;
    if (*v == '\n' || *v == '\r' || *v == 0 || *v == '-')
      return false;
    char *end;
    errno = 0;
    unsigned long long x = strtoull(v, &end, is_hex ? 16 : 10);
    if (errno || end == v || x > (is_hex ? UINT8_MAX : UINT32_MAX))
      return false;
    if (is_hex)
      ((uint8_t *)data)[i] = (uint8_t)x;
    else
      ((uint32_t *)data)[i] = (uint32_t)x;
    v = end;
  }
  while (*v == ' ' || *v == '\t')
    ++v;
  return *v == 0 || *v == '\n' || *v == '\r';
}

bool subghz_fields_read_uint32(subghz_fields_t *f, const char *k, uint32_t *d, size_t n) {
  return read_numbers(f, k, d, n, false);
}

bool subghz_fields_read_hex(subghz_fields_t *f, const char *k, uint8_t *d, size_t n) {
  return read_numbers(f, k, d, n, true);
}

bool subghz_fields_read_bool(subghz_fields_t *f, const char *k, bool *d, size_t n) {
  const char *v = find_value(f, k);
  if (!v || n != 1)
    return false;
  size_t length = strcspn(v, "\r\n");
  while (length && (v[length - 1] == ' ' || v[length - 1] == '\t'))
    --length;
  if (length == 4 && memcmp(v, "true", 4) == 0) {
    *d = true;
    return true;
  }
  if (length == 5 && memcmp(v, "false", 5) == 0) {
    *d = false;
    return true;
  }
  return false;
}

static bool write_numbers(
    subghz_fields_t *f, const char *key, const void *data, size_t count, bool is_hex, bool update) {
  size_t unit = is_hex ? 3U : FIELD_NUMBER_SIZE;
  if (!data || count == 0 || count > (SUBGHZ_FIELDS_CAPACITY - 1) / unit)
    return false;
  size_t capacity = count * unit + 1;
  size_t mark = subghz_workspace_mark();
  char *value = subghz_workspace_alloc(capacity);
  size_t offset = 0;
  for (size_t i = 0; i < count; i++) {
    int n;
    if (is_hex)
      n = snprintf(
          value + offset, capacity - offset, "%s%02X", i ? " " : "", ((const uint8_t *)data)[i]);
    else
      n = snprintf(value + offset,
                   capacity - offset,
                   "%s%lu",
                   i ? " " : "",
                   (unsigned long)((const uint32_t *)data)[i]);
    if (n < 0 || (size_t)n >= FIELD_NUMBER_SIZE) {
      subghz_workspace_rewind(mark);
      return false;
    }
    offset += (size_t)n;
  }
  bool result = write_value(f, key, value, update);
  subghz_workspace_rewind(mark);
  return result;
}

bool subghz_fields_write_uint32(subghz_fields_t *f,
                                const char *key,
                                const uint32_t *data,
                                size_t n) {
  return write_numbers(f, key, data, n, false, false);
}

bool subghz_fields_update_uint32(subghz_fields_t *f,
                                 const char *key,
                                 const uint32_t *data,
                                 size_t n) {
  return write_numbers(f, key, data, n, false, true);
}

bool subghz_fields_write_hex(subghz_fields_t *f, const char *key, const uint8_t *data, size_t n) {
  return write_numbers(f, key, data, n, true, false);
}

bool subghz_fields_update_hex(subghz_fields_t *f, const char *key, const uint8_t *data, size_t n) {
  return write_numbers(f, key, data, n, true, true);
}
