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

#ifndef WIFI_REGION_H
#define WIFI_REGION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_REGION_CODE_BYTES 2U
#define WIFI_REGION_CODE_SIZE 3U
#define WIFI_REGION_NOT_FOUND (-1)

typedef struct {
  char code[WIFI_REGION_CODE_SIZE];
  const char *name;
} wifi_region_entry_t;

typedef struct {
  char code[WIFI_REGION_CODE_SIZE];
  uint8_t first_channel;
  uint8_t channel_count;
  bool is_auto;
  uint32_t channel_mask;
} wifi_region_state_t;

// Country codes supported by esp_wifi_set_country_code() in ESP-IDF v6.1.
static const wifi_region_entry_t WIFI_REGIONS[] = {
  {"01", "World safe"},
  {"AT", "Austria"},
  {"AU", "Australia"},
  {"BE", "Belgium"},
  {"BG", "Bulgaria"},
  {"BR", "Brazil"},
  {"CA", "Canada"},
  {"CH", "Switzerland"},
  {"CN", "China"},
  {"CY", "Cyprus"},
  {"CZ", "Czechia"},
  {"DE", "Germany"},
  {"DK", "Denmark"},
  {"EE", "Estonia"},
  {"ES", "Spain"},
  {"FI", "Finland"},
  {"FR", "France"},
  {"GB", "United Kingdom"},
  {"GR", "Greece"},
  {"HK", "Hong Kong"},
  {"HR", "Croatia"},
  {"HU", "Hungary"},
  {"IE", "Ireland"},
  {"IN", "India"},
  {"IS", "Iceland"},
  {"IT", "Italy"},
  {"JP", "Japan"},
  {"KR", "South Korea"},
  {"LI", "Liechtenstein"},
  {"LT", "Lithuania"},
  {"LU", "Luxembourg"},
  {"LV", "Latvia"},
  {"MT", "Malta"},
  {"MX", "Mexico"},
  {"NL", "Netherlands"},
  {"NO", "Norway"},
  {"NZ", "New Zealand"},
  {"PL", "Poland"},
  {"PT", "Portugal"},
  {"RO", "Romania"},
  {"SE", "Sweden"},
  {"SI", "Slovenia"},
  {"SK", "Slovakia"},
  {"TW", "Taiwan"},
  {"US", "United States"},
};
#define WIFI_REGION_COUNT (sizeof(WIFI_REGIONS) / sizeof(WIFI_REGIONS[0]))

static inline int32_t wifi_region_find(const char *code) {
  if (code == NULL || strnlen(code, WIFI_REGION_CODE_SIZE) != WIFI_REGION_CODE_BYTES)
    return WIFI_REGION_NOT_FOUND;
  for (size_t index = 0; index < WIFI_REGION_COUNT; ++index) {
    if (memcmp(code, WIFI_REGIONS[index].code, WIFI_REGION_CODE_BYTES) == 0)
      return (int32_t)index;
  }
  return WIFI_REGION_NOT_FOUND;
}

#ifdef __cplusplus
}
#endif
#endif
