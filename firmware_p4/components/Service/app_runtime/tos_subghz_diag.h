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

#ifndef TOS_SUBGHZ_DIAG_H
#define TOS_SUBGHZ_DIAG_H
#include "tos_api.h"

#include "driver/rmt_rx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#define TOS_SUBGHZ_DIAG_STAGING_SLOTS 4U

#ifdef __cplusplus
extern "C" {
#endif

bool tos_subghz_diag_allocated(void);
bool tos_subghz_diag_active(void);
bool tos_subghz_diag_partial(void);
esp_err_t tos_subghz_diag_prepare(const tos_subghz_diag_config_t *config,
                                  uint32_t session,
                                  TaskHandle_t owner);
void tos_subghz_diag_detach(TaskHandle_t owner);
esp_err_t tos_subghz_diag_dispose(uint32_t session);
void tos_subghz_diag_phase(uint32_t phase, esp_err_t error);
bool tos_subghz_diag_should_stop(void);
esp_err_t tos_subghz_diag_error(void);
esp_err_t tos_subghz_diag_readback(void);
esp_err_t tos_subghz_diag_restore_path(void);
bool tos_subghz_diag_rx_done(const rmt_rx_done_event_data_t *event, QueueHandle_t queue);
esp_err_t tos_subghz_diag_capture(const rmt_rx_done_event_data_t *event);
void tos_subghz_diag_release_stage(const rmt_rx_done_event_data_t *event);
void tos_subghz_diag_arm_begin(void);
void tos_subghz_diag_arm_end(esp_err_t error);
void tos_subghz_diag_decode_begin(void);
esp_err_t
tos_subghz_diag_capture_end(const tos_subghz_signal_t *signal, esp_err_t error, uint32_t filtered);
esp_err_t tos_subghz_diag_wait_sample(void);
void tos_subghz_diag_mailbox_overwrite(void);
void tos_subghz_diag_stop_pending(bool pending);
void tos_subghz_diag_cleanup_result(esp_err_t error);

#ifdef __cplusplus
}
#endif
#endif
