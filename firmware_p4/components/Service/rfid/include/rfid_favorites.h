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

#ifndef RFID_FAVORITES_H
#define RFID_FAVORITES_H

#include "rfid_file.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_FAVORITES_HEADER "Highboy RFID favorites 1\n"
#define RFID_FAVORITES_BUFFER_SIZE \
  (sizeof(RFID_FAVORITES_HEADER) + RFID_FILE_FAVORITE_MAX * sizeof(rfid_file_path_t))

/* One transient PSRAM workspace. Only the encoded text is persisted. */
typedef struct {
  rfid_file_path_t entries[RFID_FILE_FAVORITE_MAX];
  char text[RFID_FAVORITES_BUFFER_SIZE];
  uint8_t count;
} rfid_favorites_catalog_t;

esp_err_t rfid_favorites_decode(rfid_favorites_catalog_t *catalog, size_t size);
esp_err_t rfid_favorites_encode(rfid_favorites_catalog_t *catalog, size_t *out_size);
esp_err_t rfid_favorites_apply(rfid_favorites_catalog_t *catalog,
                               const rfid_file_favorite_query_t *query,
                               const char *folder,
                               const char *name,
                               bool *out_changed,
                               rfid_file_favorites_t *out_page);
esp_err_t rfid_favorites_retarget(rfid_favorites_catalog_t *catalog,
                                  const char *folder,
                                  const char *name,
                                  const char *new_folder,
                                  const char *new_name,
                                  bool *out_changed);

#ifdef __cplusplus
}
#endif
#endif
