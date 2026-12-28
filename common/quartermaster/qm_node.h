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

#ifndef QM_NODE_H
#define QM_NODE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define QM_NODE_FRAME_BYTES 222U
#define QM_NODE_CORES 4U
#define QM_NODE_CHANNELS 40U
#define QM_NODE_PENDING 8U
#define QM_NODE_PLAN 42U
#define QM_NODE_SEEN 64U
#define QM_NODE_LEASE_MS 30000U
typedef enum { QM_NODE_JCMK, QM_NODE_BISCUIT, QM_NODE_KIND_COUNT } qm_node_kind_t;
typedef enum { QM_NODE_OFF, QM_NODE_SEARCHING, QM_NODE_CHOOSE, QM_NODE_WAITING,
 QM_NODE_SCANNING, QM_NODE_STOPPING, QM_NODE_ERROR, QM_NODE_UNSUPPORTED } qm_node_state_t;
typedef enum { QM_NODE_START, QM_NODE_STOP, QM_NODE_PAIR } qm_node_action_t;
typedef struct __attribute__((packed)) {
 uint8_t version, kind, state, active, owner, count, channel, pending;
 uint8_t core[6], candidates[QM_NODE_CORES][6];
 int8_t rssi[QM_NODE_CORES];
 uint32_t observed, sent, persisted, rejected, dropped, invalid, radio_errors;
 char message[64];
} qm_node_view_t;
typedef struct { uint8_t bytes[QM_NODE_FRAME_BYTES]; uint16_t length; uint32_t sequence, next_ms; uint8_t attempts; } qm_node_packet_t;
typedef struct {
 qm_node_view_t view;
 uint64_t session; uint32_t sequence, last_contact, next_hello, next_heartbeat, now;
 uint8_t first,last,cursor; bool paired,assigned;
 qm_node_packet_t pending[QM_NODE_PENDING];
 uint32_t candidate_ms[QM_NODE_CORES];
 /* Biscuit state stays in the worker's PSRAM allocation; the SPI view is unchanged. */
 uint8_t plan[QM_NODE_PLAN],plan_count,plan_cursor,role,controls,control_tries;
 uint8_t role_token[4],role_token_length,seen_cursor;
 uint16_t dwell_ms;
 uint32_t role_ms,next_identity,next_control;
 bool configured;
 struct { uint8_t mac[6]; int8_t rssi; uint32_t ms; bool used; } seen[QM_NODE_SEEN];
} qm_node_t;
typedef bool (*qm_node_send_t)(const uint8_t destination[6],const uint8_t *bytes,size_t length,void *context);
void qm_node_init(qm_node_t *node,unsigned kind,uint64_t session,uint32_t now);
bool qm_node_pair(qm_node_t *node,unsigned index,uint32_t now);
void qm_node_receive(qm_node_t *node,const uint8_t source[6],int8_t rssi,const uint8_t *bytes,size_t length,uint32_t now);
void qm_node_tick(qm_node_t *node,uint32_t now,qm_node_send_t send,void *context);
bool qm_node_observe(qm_node_t *node,const uint8_t bssid[6],const char *ssid,uint8_t channel,int8_t rssi,unsigned auth);
uint8_t qm_node_next_channel(qm_node_t *node);
const char *qm_node_state_name(unsigned state);
bool qm_node_mac_valid(const uint8_t mac[6]);
#ifdef __cplusplus
}
#endif
#endif
