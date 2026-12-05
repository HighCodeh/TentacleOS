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

#ifndef TOS_SUBGHZ_STREAM_H
#define TOS_SUBGHZ_STREAM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "tos_api.h"
#include "driver/rmt_rx.h"

#ifdef __cplusplus
extern "C" {
#endif

// Normal owned and bounded SDK RX. DIAG retains its independent acquisition paths.
esp_err_t tos_subghz_stream_start(uint32_t frequency);
void tos_subghz_stream_cancel(void);
// Stop RMT callbacks before close. A busy decoder retains storage and returns TIMEOUT.
esp_err_t tos_subghz_stream_close(void);
bool tos_subghz_stream_allocated(void);
esp_err_t tos_subghz_stream_push_isr(const rmt_rx_done_event_data_t *event, uint32_t arm);
void tos_subghz_stream_fail(esp_err_t error);
esp_err_t tos_subghz_stream_error(void);
esp_err_t tos_subghz_stream_drain(void);
// Producer must be quiescent. Submit only pulses already delivered by callbacks.
esp_err_t tos_subghz_stream_finish_input(void);
bool tos_subghz_stream_pending(void);
bool tos_subghz_stream_ready(void);
// Caller holds the RF lock; immutable decoded result and its exact RAW are consumed together.
int tos_subghz_stream_poll(tos_subghz_signal_t *out_signal, int32_t *out_raw, size_t *out_count);

#ifdef __cplusplus
}
#endif

#endif // TOS_SUBGHZ_STREAM_H
