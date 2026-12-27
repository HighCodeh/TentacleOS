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

#ifndef LF_RFID_RMT_H
#define LF_RFID_RMT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LF_RFID_RMT_MAX_PULSES   32768U
#define LF_RFID_RMT_QUERY_PULSES 128U

typedef struct {
  uint32_t duration_us;
  bool level;
} lf_rfid_rmt_pulse_t;

typedef enum {
  LF_RFID_RMT_RECEIVE = 0,
  LF_RFID_RMT_EMULATE,
  LF_RFID_RMT_PROGRAM,
  LF_RFID_RMT_QUERY,
  LF_RFID_RMT_MODE_COUNT,
} lf_rfid_rmt_mode_t;

/* One task owns the reservation. Final power-off rejects new work on open channels.
 * After a failed close only retry close.
 */
esp_err_t lf_rfid_rmt_open(lf_rfid_rmt_mode_t mode);
esp_err_t lf_rfid_rmt_receive_start(void);
/* Rearm only after the final DMA block has been drained, including an empty final block. */
esp_err_t lf_rfid_rmt_receive_read(lf_rfid_rmt_pulse_t *out_pulses,
                                   size_t capacity,
                                   size_t *out_count,
                                   bool *out_complete);
/* QUERY requires an armed RX. QUERY and PROGRAM submit once. EMULATE repeats until close. */
esp_err_t lf_rfid_rmt_transmit(const lf_rfid_rmt_pulse_t *pulses, size_t count);
esp_err_t lf_rfid_rmt_transmit_status(bool *out_done);
esp_err_t lf_rfid_rmt_close(void);

#ifdef __cplusplus
}
#endif
#endif
