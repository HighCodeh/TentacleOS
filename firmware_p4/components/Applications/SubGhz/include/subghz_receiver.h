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

#ifndef SUBGHZ_RECEIVER_H
#define SUBGHZ_RECEIVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "subghz_raw_file.h"

#include "cc1101.h"
#include "subghz_analyzer.h"
#include "subghz_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Receiver operating mode.
 */
typedef enum {
  SUBGHZ_MODE_SCAN = 0, /**< @brief Scan for known protocols. */
  SUBGHZ_MODE_RAW,      /**< @brief Capture raw signal data. */
  SUBGHZ_MODE_READ,     /**< @brief Continuous decoded/RAW history for the Read screen. */
  SUBGHZ_MODE_COUNT     /**< @brief Number of receiver modes (sentinel). */
} subghz_mode_t;

#define SUBGHZ_RX_RSSI_SAMPLES     64
#define SUBGHZ_RX_HISTORY_CAPACITY 32
#define SUBGHZ_RAW_RSSI_OFF        (-127)
#define SUBGHZ_RAW_RSSI_MIN        (-120)
#define SUBGHZ_RAW_RSSI_MAX        (-20)

typedef enum {
  SUBGHZ_RX_PHASE_WAITING,
  SUBGHZ_RX_PHASE_CAPTURING,
  SUBGHZ_RX_PHASE_ANALYZING,
  SUBGHZ_RX_PHASE_COMPLETE,
  SUBGHZ_RX_PHASE_COUNT
} subghz_rx_phase_t;

typedef struct {
  subghz_rx_phase_t phase;
  uint32_t frequency_hz;
  uint32_t elapsed_ms;
  uint32_t pulse_count;
  uint32_t frame_count;
  bool is_limited;
  bool has_capture_rssi;
  int16_t capture_rssi_dbm;
  bool raw_recording;
  bool raw_gate_open;
  int16_t raw_threshold_dbm;
  uint32_t rejected_bursts;
  uint32_t rssi_sequence;
  uint32_t rssi_count;
  int16_t rssi_dbm[SUBGHZ_RX_RSSI_SAMPLES];
} subghz_rx_progress_t;

/* Chronological RSSI samples and acquisition state; never touches the radio. */
bool subghz_receiver_get_progress(subghz_rx_progress_t *out_progress);

/**
 * @brief Latest capture published by the receiver task for UI consumers.
 */
typedef struct {
  uint32_t seq;       /**< @brief Capture counter; 0 means nothing captured yet. */
  bool decoded;       /**< @brief true if a known protocol was decoded. */
  subghz_data_t data; /**< @brief Decoded fields; protocol_name points to name_buf. */
  char name_buf[32];  /**< @brief Backing storage for data.protocol_name. */
  char save_name[40]; /**< @brief Suggested name; no file exists until explicit save. */
  bool is_limited;    /**< Capture ended at a bounded time/buffer limit. */
  uint32_t pulse_count;
  uint32_t frame_count;
  uint32_t matching_frames;
  uint32_t elapsed_ms;
  bool has_rssi;
  int16_t rssi_dbm;
  cc1101_radio_config_t radio;
  uint32_t freq;                     /**< @brief Frequency in Hz at the moment of capture. */
  subghz_analyzer_result_t analysis; /**< @brief Timing/modulation analysis of the capture. */
} subghz_rx_result_t;

typedef struct {
  subghz_rx_result_t result;
  uint32_t receptions;
  bool is_saved;
} subghz_rx_history_entry_t;

typedef struct {
  uint32_t count;
  uint32_t revision;
  bool is_full;
} subghz_rx_history_status_t;

/* READ resumes the retained history. discard() clears it on session exit.
 * Stable sequence IDs address both history and one-shot captures. No borrowed buffers. */
bool subghz_receiver_history_status(subghz_rx_history_status_t *out_status);
bool subghz_receiver_history_get(uint32_t index, subghz_rx_history_entry_t *out_entry);

/**
 * @brief Copy the most recent capture published by the receiver task.
 *
 * @param out  Destination buffer.
 * @return true if a capture is available (out is filled), false otherwise.
 */
bool subghz_receiver_get_result(subghz_rx_result_t *out);

/* Pending capture is bounded PSRAM, retained until discard or the next start.
 * The caller owns copy_capture output and must free it. Sequence rejects stale results:
 * copy_capture and save return ESP_ERR_NOT_FOUND once the capture is no longer retained. */
esp_err_t subghz_receiver_copy_capture(uint32_t sequence, char **out_text);
esp_err_t subghz_receiver_save(uint32_t sequence, const char *name);
/* Copies the selected snapshot before dispatch. SD writes run outside the UI task.
 * Completion remains queryable until the next accepted asynchronous save. */
esp_err_t subghz_receiver_save_async(uint32_t sequence, const char *name);
bool subghz_receiver_save_complete(uint32_t sequence, esp_err_t *out_error);
void subghz_receiver_discard(void);
esp_err_t subghz_receiver_acquire_raw(uint32_t sequence, subghz_raw_file_t **out_file);

/**
 * @brief Start the Sub-GHz receiver.
 *
 * @param mode    Operating mode (scan or raw).
 * @param preset  CC1101 radio preset configuration.
 * @param freq    Center frequency in Hz.
 * @return esp_err_t ESP_OK on success, or an error code on failure.
 */
esp_err_t subghz_receiver_start(subghz_mode_t mode, cc1101_preset_t preset, uint32_t freq);
/* Copies the configuration before creating the RX worker. */
esp_err_t subghz_receiver_start_configured(subghz_mode_t mode,
                                           const cc1101_radio_config_t *config,
                                           uint32_t freq);

/* RAW preview keeps RX/RSSI active without saving pulses. A fixed frequency is required.
 * record() arms the stream; the RSSI gate keeps a one-second tail after a crossing.
 * Changing the threshold affects subsequent blocks, never rewrites accepted data. */
esp_err_t subghz_receiver_start_raw(const cc1101_radio_config_t *config,
                                    uint32_t freq,
                                    int16_t threshold_dbm);
esp_err_t subghz_receiver_raw_record(void);
esp_err_t subghz_receiver_raw_set_threshold(int16_t threshold_dbm);

/**
 * @brief Request receiver shutdown; its worker retains the radio until RMT cleanup succeeds.
 */
void subghz_receiver_stop(void);

/* Finalize collected pulses without discarding them; no SD write. */
void subghz_receiver_finish(void);

/**
 * @brief Check whether the receiver is currently running.
 *
 * @return true while starting, receiving or draining hardware; false only once released.
 */
bool subghz_receiver_is_running(void);

/** First worker failure, retained until the next accepted start. */
esp_err_t subghz_receiver_get_error(void);

#ifdef __cplusplus
}
#endif

#endif // SUBGHZ_RECEIVER_H
