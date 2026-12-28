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

#ifndef QUARTERMASTER_PREFERENCES_H
#define QUARTERMASTER_PREFERENCES_H
#include "esp_err.h"
#include "qm_credentials.h"
#include "qm_theme.h"
#ifdef __cplusplus
extern "C" {
#endif
// Internal uploader access; never expose values through UI or Host Link.
unsigned quartermaster_preferences_theme(void);
esp_err_t quartermaster_preferences_set_theme(unsigned theme);
esp_err_t quartermaster_preferences_read(qm_credential_t field, char *out, size_t capacity);
esp_err_t quartermaster_preferences_status(qm_credentials_status_t *out_status);
esp_err_t quartermaster_preferences_set(qm_credential_t field, const char *value, size_t length);
#ifdef __cplusplus
}
#endif
#endif
