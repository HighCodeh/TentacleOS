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

#ifndef WARDRIVE_PREVIEW_H
#define WARDRIVE_PREVIEW_H
#include "wardrive.h"
#include "spi_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  wardrive_row_t rows[WARDRIVE_UI_ROWS];
  uint8_t bssid[WARDRIVE_UI_ROWS][6];
  unsigned count;
} wardrive_preview_t;
/* One completed scan owns this bounded strongest-first preview. */
void wardrive_preview_add(wardrive_preview_t *preview, const spi_ward_record_t *ap, bool located);
#ifdef __cplusplus
}
#endif
#endif
