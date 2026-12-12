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

#ifndef HOST_LINK_NFC_DICTIONARY_H
#define HOST_LINK_NFC_DICTIONARY_H
#include "host_link_rf.h"
#ifdef __cplusplus
extern "C" {
#endif
bool host_nfc_dictionary_is_active(void);
void host_nfc_dictionary_stop(void);
uint8_t host_nfc_dictionary_handle(host_rf_request_t *request);
#ifdef __cplusplus
}
#endif
#endif
