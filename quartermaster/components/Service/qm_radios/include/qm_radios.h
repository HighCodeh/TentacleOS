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

#ifndef QM_RADIOS_H
#define QM_RADIOS_H
#include "qm_core.h"
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
  QM_RADIOS_LORA_TOGGLE,
  QM_RADIOS_LORA_PROFILE,
  QM_RADIOS_SDR_TOGGLE,
  QM_RADIOS_SDR_MODE,
  QM_RADIOS_SDR_TUNE,
  QM_RADIOS_COMMAND_COUNT
} qm_radios_command_t;
esp_err_t qm_radios_init(void);
void qm_radios_command(qm_radios_command_t command);
void qm_radios_snapshot(qm_snapshot_t *view);
bool qm_radios_event(qm_radio_event_t *event);
bool qm_radios_usb_requested(void);
void qm_radios_usb_ready(bool ready);
void qm_radios_power(bool ready);
#ifdef __cplusplus
}
#endif
#endif
