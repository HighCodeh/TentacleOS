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

/**
 * @file lora_session.h
 * @brief One-stack LoRa mesh session manager and unified UI-facing view.
 *
 * The SX1262 radio is single-owner, so Meshtastic and MeshCore cannot run at the
 * same time. This module starts the chosen stack (which brings up the radio
 * itself), tracks which one is running, and exposes a protocol-agnostic view the
 * chat hub reads: a local ring of sent/received text messages and a node list.
 * Switching protocols requires a successful checked whole-stack stop.
 */

#ifndef LORA_SESSION_H
#define LORA_SESSION_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sx1262_types.h"

typedef enum {
  LORA_PROTO_NONE = 0,
  LORA_PROTO_MESHTASTIC,
  LORA_PROTO_MESHCORE,
} lora_proto_t;

/** @brief One entry in the local chat ring. */
typedef struct {
  bool outgoing;
  bool has_rf;
  int16_t rssi_dbm;
  int8_t snr_db;
  lora_proto_t proto;
  char who[24];
  char text[160];
} lora_msg_t;

/** Queue/backend state, not a delivery acknowledgement from another node. */
typedef struct {
  uint16_t queued;
  bool processing;
  uint32_t completed;
  esp_err_t last_error;
} lora_tx_status_t;

esp_err_t lora_session_tx_status(lora_tx_status_t *out);

/** @brief Protocol-agnostic node/contact summary. */
typedef struct {
  char name[32];
  int16_t rssi;
  float snr;
  uint8_t identity[32];
  uint8_t identity_len;
  bool has_rf;
  bool has_seen;
  uint32_t seen_age_s;
} lora_node_t;

#define LORA_NODE_CAPACITY 150
#define LORA_NODE_RECENT_S (15u * 60u)

/** Local RF evidence only; never call for phone/MQTT imports or outgoing packets. */
void lora_session_note_node_rx(
    lora_proto_t proto, const uint8_t *identity, uint8_t length, int16_t rssi, float snr);

/**
 * @brief Start the selected mesh stack (idempotent for the same protocol).
 *
 * The stack's app_start brings up the SX1262 itself. The radio is single-owner,
 * so once a protocol is running a request for a different one is refused.
 *
 * @param proto  Protocol to start.
 * @return ESP_OK if started (or already running that protocol);
 *         ESP_ERR_INVALID_STATE if a different protocol already owns the radio;
 *         an esp_err_t from the stack on failure.
 */
esp_err_t lora_session_start(lora_proto_t proto);
esp_err_t lora_session_stop(lora_proto_t proto);
/** Refuse adoption; out_owned is true until a newly started stack is fully stopped. */
esp_err_t lora_session_start_owned(lora_proto_t proto, void *owner, bool *out_owned);
esp_err_t lora_session_stop_owned(lora_proto_t proto, void *owner);
/** Volatile lab PHY; preserves protocol framing/sync, never writes NVS. */
esp_err_t lora_session_start_radio_owned(lora_proto_t proto,
                                         void *owner,
                                         const sx1262_config_t *radio,
                                         bool *out_owned);
/** Synchronous app_start only, under the session start guard. */
bool lora_session_radio_is_overridden(void);
void lora_session_apply_start_radio(sx1262_config_t *radio);
/** Native-worker queue: peer is 4-byte big-endian MT node or 32-byte MC public key. */
esp_err_t lora_session_send_direct(const char *text, const uint8_t *peer, uint8_t peer_len);
esp_err_t lora_session_advertise(void);

/** Firmware owner tokens outlive workers; release only after checked hardware cleanup. */
esp_err_t lora_session_radio_reserve(void *owner);
esp_err_t lora_session_radio_release(void *owner);

/** @brief Protocol currently owning the radio, or LORA_PROTO_NONE. */
lora_proto_t lora_session_active(void);

/**
 * @brief Queue a broadcast / public-channel text on the active protocol.
 *
 * Copies 1..159 UTF-8 bytes into a four-entry queue. ESP_OK means accepted,
 * not transmitted or delivered. The native poll task consumes one entry per
 * iteration; only successful backend submissions enter the outgoing chat ring.
 *
 * @param text  UTF-8 text to send.
 * @return ESP_OK on acceptance, ESP_ERR_INVALID_STATE if no stack is running,
 *         ESP_ERR_TIMEOUT if the queue/lock is busy, ESP_ERR_INVALID_ARG for invalid text.
 */
esp_err_t lora_session_send_text(const char *text);

/** @brief Native stack poll task only: consume at most one queued message. */
void lora_session_process_tx(lora_proto_t proto);

/** Copy a node or count (out may be NULL); inactive session and lock errors propagate. */
esp_err_t lora_session_nodes_snapshot(uint16_t index, lora_node_t *out, uint16_t *out_count);

#define LORA_SESSION_PUBLIC_KEY_BYTES 32U
// Reports stored public-key material, not verified identity or delivery guarantees.
esp_err_t lora_session_peer_key(const uint8_t *peer,
                                uint8_t peer_len,
                                uint8_t out_key[LORA_SESSION_PUBLIC_KEY_BYTES],
                                bool *out_has_key);

/** Internal database guard; never call callbacks while held. */
esp_err_t lora_session_nodes_acquire(void);
void lora_session_nodes_release(void);

/** @brief Number of messages currently held in the local chat ring. */
uint16_t lora_session_msg_count(void);

/**
 * @brief Atomically copy messages newer than a caller-held sequence cursor.
 *
 * Reads the ring under a single lock so the (oldest, total) window stays
 * consistent even while the mesh poll task pushes concurrently. Advances
 * @p io_seq past the copied messages; on first use pass 0 and it snaps forward
 * to the oldest message still held.
 *
 * @param io_seq  In/out absolute sequence cursor.
 * @param out     Destination buffer.
 * @param max     Capacity of @p out.
 * @return Number of messages copied (call again while it returns @p max).
 */
uint16_t lora_session_msg_since(uint32_t *io_seq, lora_msg_t *out, uint16_t max);

/** Copy the current tail without consuming another reader's cursor. */
esp_err_t lora_session_msg_cursor(uint32_t *out_seq);

/** @brief Number of known nodes/contacts on the active protocol. */
uint16_t lora_session_node_count(void);

/**
 * @brief Copy a node/contact summary by index.
 * @return true if @p idx is valid.
 */
bool lora_session_node_get(uint16_t idx, lora_node_t *out);

/**
 * @brief Append a received message to the local chat ring.
 *
 * Called from the mesh poll task (NOT the LVGL thread) by the backend RX taps.
 *
 * @param who   Short sender label.
 * @param text  Received text.
 */
void lora_session_on_rx_text(const char *who, const char *text);
/** RX tap with measured packet metadata; non-radio sources use on_rx_text. */
void lora_session_on_rx_radio(const char *who, const char *text, int16_t rssi_dbm, int8_t snr_db);

/** @brief True if a companion app is connected over the phone bridge (C5). */
bool lora_session_app_connected(void);

/**
 * @brief Start phone-bridge BLE advertising for the active protocol.
 *
 * Idempotent; the transport terminates on the C5 co-processor.
 *
 * @return ESP_OK on success, ESP_ERR_INVALID_STATE if no stack is running.
 */
esp_err_t lora_session_app_connect(void);

#ifdef __cplusplus
}
#endif

#endif // LORA_SESSION_H
