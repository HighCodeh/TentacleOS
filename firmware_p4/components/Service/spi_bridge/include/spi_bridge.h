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

#ifndef SPI_BRIDGE_H
#define SPI_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "spi_protocol.h"

/**
 * @brief Callback invoked when a stream frame is received from the slave.
 *
 * @param id      SPI function identifier of the stream.
 * @param payload Pointer to the frame payload data.
 * @param len     Length of the payload in bytes.
 */
typedef void (*spi_stream_cb_t)(spi_id_t id, const uint8_t *payload, uint8_t len);

/**
 * @brief Initialize the SPI master bridge.
 *
 * @return
 *   - ESP_OK on success
 *   - Error code from the SPI PHY driver on failure
 */
esp_err_t spi_bridge_master_init(void);

/**
 * @brief Initialize the SPI master bridge in a specific handshake mode.
 *
 * spi_bridge_master_init() is the same as calling this with
 * SPI_BRIDGE_MODE_IRQ. Use SPI_BRIDGE_MODE_POLL on boards without an IRQ trace;
 * the C5 slave must be initialized in the matching mode.
 *
 * @param mode  SPI_BRIDGE_MODE_IRQ (default) or SPI_BRIDGE_MODE_POLL.
 * @return ESP_OK on success, or an error code from the PHY driver.
 */
esp_err_t spi_bridge_master_init_mode(spi_bridge_mode_t mode);

/**
 * Select a diagnostic bridge clock of 2, 4 or 10 MHz. Serializes the complete
 * PHY
 * switch/rollback with all bridge traffic (1000 ms lock timeout). No wire
 * protocol change,
 * command replay, persisted setting or chip reset. Refuses
 * changes during a suspended/legacy
 * session. A missing PHY after failed
 * rollback marks the bridge dead; normal requests then fail
 * closed.
 */
esp_err_t spi_bridge_set_clock_hz(uint32_t hz);

/**
 * Current configured clock; zero if no normal PHY or the snapshot lock times
 * out (1000 ms).
 * Must not be called by a task already holding the bridge lock.
 */
uint32_t spi_bridge_get_clock_hz(void);

/**
 * @brief Return the timeout (ms) for a given SPI command ID.
 *
 * Returns SPI_TIMEOUT_DEFAULT_MS unless the command is in the override
 * table (e.g. WiFi commands which need more time).
 *
 * @param id  SPI command identifier.
 * @return    Timeout in milliseconds.
 */
uint32_t spi_bridge_get_timeout(spi_id_t id);

/**
 * @brief Run an async scan on the C5 without holding the bridge for its duration.
 *
 * Fires @p scan_id (the C5 starts the scan and returns immediately), then polls
 * @p status_id until it reports the scan finished. Results are fetched by the
 * caller afterwards as before. Returns ESP_OK when done, ESP_ERR_TIMEOUT if the
 * status never cleared.
 */
esp_err_t
spi_bridge_run_scan(spi_id_t scan_id, spi_id_t status_id, const uint8_t *payload, uint8_t len);

/**
 * @brief Mark the bridge as alive or dead.
 *
 * When dead, spi_bridge_send_command returns ESP_ERR_INVALID_STATE
 * immediately without attempting transmission. Used to silence the
 * polling spam when the C5 SPI bridge is not connected/responding.
 *
 * @param alive true if the C5 is responding, false otherwise.
 */
void spi_bridge_set_alive(bool alive);

// Recovery excludes all callers except its supervisor until finish. Begin drains
// the blocking master transaction; failure never authorizes a hardware reset.
esp_err_t spi_bridge_recovery_begin(uint32_t timeout_ms);
void spi_bridge_recovery_finish(bool alive);
uint32_t spi_bridge_link_generation(void);
// Scoped maintenance excludes automatic recovery, but permits normal SPI OTA.
bool spi_bridge_recovery_permitted(void);
// Idle RPC admission is independent of automatic-reset inhibition and its grace period.
bool spi_bridge_idle_request_permitted(void);
// Permanent until P4 restart: shutdown, ROM programming or uncertain OTA state.
void spi_bridge_recovery_disable(void);
bool spi_bridge_recovery_is_disabled(void);
esp_err_t spi_bridge_maintenance_begin(void);
void spi_bridge_maintenance_end(void);

/**
 * @brief Whether the bridge is currently marked alive.
 *
 * @return true if send_command will attempt transmission, false if it
 * short-circuits (C5 not detected yet). Used by the link monitor.
 */
bool spi_bridge_is_alive(void);

/**
 * @brief Suspend or resume the normal TentacleOS bridge traffic.
 *
 * When suspended, spi_bridge_send_command and the stream poller return
 * ESP_ERR_INVALID_STATE without touching the bus, and any in-flight
 * transaction is drained. Used to hand the SPI bus to the legacy
 * (InkTest-protocol) recovery client without the two protocols colliding.
 *
 * @param suspended true to quiesce the bridge, false to resume.
 */
void spi_bridge_suspend(bool suspended);

/**
 * @brief Send a command to the SPI slave and receive the response.
 *
 * @param id           Command identifier.
 * @param payload      Pointer to the command payload (may be NULL).
 * @param len          Payload length in bytes.
 * @param out_header   Pointer to store the response header (may be NULL). Its
 *                     length field reports how many payload bytes were written.
 * @param out_payload  Buffer to store the response payload (may be NULL).
 * @param out_capacity Size of out_payload in bytes. The copy is clamped to this,
 *                     so a slave that announces (or a corrupted length that
 *                     inflates) more bytes than the buffer holds cannot overflow
 *                     it. Ignored when out_payload is NULL; pass 0 there.
 * @param timeout_ms   Maximum time to wait for the response in milliseconds.
 * @return
 *   - ESP_OK on success
 *   - ESP_ERR_TIMEOUT if the slave did not respond in time
 *   - ESP_ERR_INVALID_ARG if payload length exceeds the maximum
 *   - ESP_ERR_INVALID_RESPONSE on protocol errors
 */
esp_err_t spi_bridge_send_command(spi_id_t id,
                                  const uint8_t *payload,
                                  uint8_t len,
                                  spi_header_t *out_header,
                                  uint8_t *out_payload,
                                  size_t out_capacity,
                                  uint32_t timeout_ms);

typedef struct {
  uint32_t token;
  const uint8_t *tx_data;
  size_t tx_length;
  uint8_t *rx_data;
  size_t rx_capacity;
  size_t rx_length;
  bool tx_accepted;
} spi_bridge_ethernet_exchange_t;

// Requires SPI_ETHERNET_CAP_PACKET from the peer. Caller retains both packet buffers.
esp_err_t spi_bridge_ethernet_exchange(spi_bridge_ethernet_exchange_t *exchange,
                                       uint32_t timeout_ms);

/**
 * @brief Acquire the bridge transaction lock, waiting up to @p timeout_ms for any
 *        in-flight command to finish. While held, no command runs. Intended for a
 *        caller that must safely stop a task which may be mid-transaction (e.g.
 *        force-killing an app): lock, delete the task, unlock. Do NOT call
 *        spi_bridge_send_command while holding it (it would deadlock). Must be
 *        unlocked from the same task.
 * @return ESP_OK if acquired, ESP_ERR_TIMEOUT otherwise.
 */
esp_err_t spi_bridge_lock(uint32_t timeout_ms);
// Caller holds bridge lock + maintenance and checked peer capability/idle state.
// Retains the lock on all outcomes; a lost reply may mean the peer is asleep.
esp_err_t spi_bridge_request_deep_sleep_locked(uint32_t timeout_ms);

typedef enum {
  SPI_BRIDGE_PHASE_LOCAL,
  SPI_BRIDGE_PHASE_LOCK,
  SPI_BRIDGE_PHASE_SEND,
  SPI_BRIDGE_PHASE_RECEIVE,
  SPI_BRIDGE_PHASE_VALIDATE,
  SPI_BRIDGE_PHASE_PEER,
  SPI_BRIDGE_PHASE_COUNT
} spi_bridge_phase_t;

// Per-call outcome, never a shared last-error snapshot. TIMEOUT + LOCK proves no
// request was sent. SEND and later phases may have executed and must not be retried
// as a new command solely on the basis of this result.
esp_err_t spi_bridge_send_command_with_phase(spi_id_t id,
                                             const uint8_t *payload,
                                             uint8_t len,
                                             spi_header_t *out_header,
                                             uint8_t *out_payload,
                                             size_t out_capacity,
                                             uint32_t timeout_ms,
                                             spi_bridge_phase_t *out_phase);

typedef enum {
  SPI_BRIDGE_FAILURE_BOARD,
  SPI_BRIDGE_FAILURE_ETHERNET,
  SPI_BRIDGE_FAILURE_OTHER,
  SPI_BRIDGE_FAILURE_COUNT
} spi_bridge_failure_group_t;

typedef struct {
  spi_id_t command;
  spi_bridge_phase_t phase;
  esp_err_t error;
  int64_t time_us;
  int64_t elapsed_us;
  uint32_t count;
} spi_bridge_failure_t;

/** Read retained failures without accessing C5; clear before a diagnostic test. */
esp_err_t spi_bridge_get_failures(spi_bridge_failure_t *out_failures, bool is_clear);

/** @brief Release the bridge transaction lock taken with spi_bridge_lock. */
void spi_bridge_unlock(void);

/**
 * @brief Register a callback for stream frames with the given SPI ID.
 *
 * @param id  SPI function identifier to listen for.
 * @param cb  Callback function to invoke on stream frames.
 */
void spi_bridge_register_stream_cb(spi_id_t id, spi_stream_cb_t cb);

/**
 * @brief Unregister a previously registered stream callback.
 *
 * @param id  SPI function identifier to stop listening for.
 */
void spi_bridge_unregister_stream_cb(spi_id_t id);

/** After unregister, wait for callbacks already dispatched by the stream worker. */
esp_err_t spi_bridge_stream_barrier(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif // SPI_BRIDGE_H
