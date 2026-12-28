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

#include "qm_credentials.h"

#define QM_KEY_ASCII_FIRST 33U
#define QM_KEY_ASCII_LAST  126U
static const char *const KEY_LABELS[QM_CREDENTIAL_COUNT] = {
    "WiGLE API Name", "WiGLE API Token", "WDGWars API Key", "Wardrift API Key"};
const char *qm_credentials_label(qm_credential_t field) {
  return field >= 0 && field < QM_CREDENTIAL_COUNT ? KEY_LABELS[field] : "Unknown key";
}
bool qm_credentials_valid(qm_credential_t field, const char *value, size_t length) {
  if (field < 0 || field >= QM_CREDENTIAL_COUNT || value == NULL || length > QM_KEY_MAX_BYTES)
    return false;
  for (size_t i = 0; i < length; i++) {
    unsigned char c = (unsigned char)value[i];
    if (c < QM_KEY_ASCII_FIRST || c > QM_KEY_ASCII_LAST || (field == QM_KEY_WIGLE_NAME && c == ':'))
      return false;
  }
  return true;
}
unsigned qm_credentials_sites(uint8_t present) {
  return ((present & 3U) == 3U) + ((present & 4U) != 0) + ((present & 8U) != 0);
}
void qm_credentials_wipe(void *buffer, size_t size) {
  volatile unsigned char *bytes = buffer;
  while (size--)
    *bytes++ = 0;
}
