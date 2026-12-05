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

#include "wardrive_preview.h"
#include <stdio.h>
#include <string.h>
#define PREVIEW_SSID_BYTES  32U
#define PREVIEW_BSSID_BYTES 6U

void wardrive_preview_add(wardrive_preview_t *preview, const spi_ward_record_t *ap, bool located) {
  for (unsigned i = 0; i < preview->count; i++) {
    if (!memcmp(preview->bssid[i], ap->bssid, PREVIEW_BSSID_BYTES)) {
      if (preview->rows[i].rssi >= ap->rssi)
        return;
      for (unsigned j = i + 1; j < preview->count; j++) {
        preview->rows[j - 1] = preview->rows[j];
        memcpy(preview->bssid[j - 1], preview->bssid[j], PREVIEW_BSSID_BYTES);
      }
      preview->count--;
      break;
    }
  }
  unsigned position = 0;
  while (position < preview->count && preview->rows[position].rssi >= ap->rssi)
    position++;
  if (position == WARDRIVE_UI_ROWS)
    return;
  if (preview->count < WARDRIVE_UI_ROWS)
    preview->count++;
  for (unsigned i = preview->count - 1; i > position; i--) {
    preview->rows[i] = preview->rows[i - 1];
    memcpy(preview->bssid[i], preview->bssid[i - 1], PREVIEW_BSSID_BYTES);
  }
  wardrive_row_t *row = &preview->rows[position];
  memset(row, 0, sizeof(*row));
  bool printable = true;
  for (unsigned i = 0; i < PREVIEW_SSID_BYTES && ap->ssid[i]; i++) {
    if (ap->ssid[i] < 32 || ap->ssid[i] >= 127)
      printable = false;
    row->ssid[i] = (char)ap->ssid[i];
  }
  // The small app font is ASCII; retain an AP identity instead of question marks.
  if (!ap->ssid[0] || !printable)
    snprintf(row->ssid,
             sizeof(row->ssid),
             "%s %02X:%02X:%02X",
             ap->ssid[0] ? "AP" : "Hidden",
             ap->bssid[3],
             ap->bssid[4],
             ap->bssid[5]);
  memcpy(preview->bssid[position], ap->bssid, PREVIEW_BSSID_BYTES);
  row->rssi = ap->rssi;
  row->channel = ap->channel;
  row->auth = ap->authmode;
  row->located = located;
}
