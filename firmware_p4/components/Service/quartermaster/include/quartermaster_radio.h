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

#ifndef QUARTERMASTER_RADIO_H
#define QUARTERMASTER_RADIO_H
#include "quartermaster_service.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
  QUARTERMASTER_LORA_START,
  QUARTERMASTER_LORA_STOP,
  QUARTERMASTER_LORA_PROFILE,
  QUARTERMASTER_SDR_START,
  QUARTERMASTER_SDR_STOP,
  QUARTERMASTER_SDR_MODE,
  QUARTERMASTER_SDR_TUNE,
  QUARTERMASTER_SDR_DOWN,
  QUARTERMASTER_SDR_UP,
  QUARTERMASTER_SDR_STEP,
  QUARTERMASTER_SDR_GAIN,
  QUARTERMASTER_RADIO_CONTROL_COUNT
} quartermaster_radio_control_t;
esp_err_t quartermaster_radio_control(quartermaster_owner_t owner,
                                      quartermaster_radio_control_t control);
void quartermaster_radio_snapshot(qm_snapshot_t *out);
void quartermaster_radio_cancel(quartermaster_owner_t owner);
void quartermaster_radio_keepalive(void);
// Returns OWNER_NONE when the receiver is idle; resource cleanup retains ownership.
quartermaster_owner_t quartermaster_radio_owner(bool sdr);
#ifdef __cplusplus
}
#endif
#endif
