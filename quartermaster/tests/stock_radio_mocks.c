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

#include "quartermaster_radio.h"
void quartermaster_radio_snapshot(qm_snapshot_t *out) {(void)out;}
void quartermaster_radio_cancel(quartermaster_owner_t owner) {(void)owner;}
void quartermaster_radio_keepalive(void) {}
quartermaster_owner_t quartermaster_radio_owner(bool sdr) {(void)sdr;return QUARTERMASTER_OWNER_NONE;}
esp_err_t quartermaster_radio_control(quartermaster_owner_t owner, quartermaster_radio_control_t control) {
  return quartermaster_owner_valid(owner) && (unsigned)control < QUARTERMASTER_RADIO_CONTROL_COUNT ? ESP_OK : ESP_ERR_INVALID_ARG;
}
