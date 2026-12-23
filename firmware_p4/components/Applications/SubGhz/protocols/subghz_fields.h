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

#ifndef SUBGHZ_FIELDS_H
#define SUBGHZ_FIELDS_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SUBGHZ_FIELDS_CAPACITY 16384U

typedef struct {
  char *text;
  size_t capacity;
} subghz_text_t;

typedef struct {
  char text[SUBGHZ_FIELDS_CAPACITY];
  size_t cursor;
  bool failed;
} subghz_fields_t;

subghz_text_t *subghz_text_alloc(void);
void subghz_text_set_n(subghz_text_t *s, const subghz_text_t *value, size_t start, size_t n);
void subghz_text_cat(subghz_text_t *s, const char *value);
void subghz_text_printf(subghz_text_t *s, const char *format, ...);
void subghz_text_cat_printf(subghz_text_t *s, const char *format, ...);
void subghz_text_trim(subghz_text_t *s);
bool subghz_fields_rewind(subghz_fields_t *f);
bool subghz_fields_read_string(subghz_fields_t *f, const char *key, subghz_text_t *s);
bool subghz_fields_write_string(subghz_fields_t *f, const char *key, const char *s);
bool subghz_fields_update_string(subghz_fields_t *f, const char *key, const char *s);
bool subghz_fields_read_uint32(subghz_fields_t *f, const char *k, uint32_t *d, size_t n);
bool subghz_fields_read_hex(subghz_fields_t *f, const char *k, uint8_t *d, size_t n);
bool subghz_fields_read_bool(subghz_fields_t *f, const char *k, bool *d, size_t n);
bool subghz_fields_write_uint32(subghz_fields_t *f,
                                const char *key,
                                const uint32_t *data,
                                size_t n);
bool subghz_fields_update_uint32(subghz_fields_t *f,
                                 const char *key,
                                 const uint32_t *data,
                                 size_t n);
bool subghz_fields_write_hex(subghz_fields_t *f, const char *key, const uint8_t *data, size_t n);
bool subghz_fields_update_hex(subghz_fields_t *f, const char *key, const uint8_t *data, size_t n);

#ifdef __cplusplus
}
#endif

#endif
