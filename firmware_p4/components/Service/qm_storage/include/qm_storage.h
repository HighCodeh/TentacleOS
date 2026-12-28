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

#ifndef QM_STORAGE_H
#define QM_STORAGE_H
#include "qm_core.h"
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
#define QM_PATH_BYTES 240
typedef struct {
  FILE *csv, *observations, *alerts, *radios;
  char directory[QM_PATH_BYTES - 40];
  bool failed;
  uint32_t last_flush_ms, written, recovered, radio_written;
} qm_storage_t;
bool qm_storage_open(qm_storage_t *storage, const char *root, uint32_t session_id);
bool qm_storage_observation(const qm_observation_t *observation,
                            const wardrive_fix_t *fix,
                            void *context);
bool qm_storage_alert(const qm_alert_t *alert, void *context);
bool qm_storage_radio(qm_storage_t *storage,
                      const qm_radio_event_t *event,
                      const wardrive_fix_t *fix);
bool qm_storage_flush(qm_storage_t *storage);
bool qm_storage_close(qm_storage_t *storage);
bool qm_storage_finish(qm_storage_t *storage, const qm_snapshot_t *snapshot);
bool qm_storage_recover_file(const char *path, const char *destination);
unsigned qm_storage_recover(const char *root);
bool qm_storage_config(const char *path, qm_config_t *config);
#ifdef __cplusplus
}
#endif
#endif
