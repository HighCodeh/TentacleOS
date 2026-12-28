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

#ifndef QM_NODE_TEST_NOW_H
#define QM_NODE_TEST_NOW_H
#include "qm_test_hal.h"
#define WIFI_IF_STA 0
typedef struct {int8_t rssi;} wifi_pkt_rx_ctrl_t;
typedef struct {const uint8_t *src_addr;const wifi_pkt_rx_ctrl_t *rx_ctrl;} esp_now_recv_info_t;
typedef struct {uint8_t peer_addr[6],channel,ifidx;bool encrypt;} esp_now_peer_info_t;
typedef void (*esp_now_recv_cb_t)(const esp_now_recv_info_t *,const uint8_t *,int);
typedef struct {uint8_t unused;} wifi_tx_info_t;
typedef int esp_now_send_status_t;
#define ESP_NOW_SEND_SUCCESS 0
typedef void (*esp_now_send_cb_t)(const wifi_tx_info_t *,esp_now_send_status_t);
esp_err_t esp_now_register_send_cb(esp_now_send_cb_t);
esp_err_t esp_now_del_peer(const uint8_t *);
bool esp_now_is_peer_exist(const uint8_t *);
esp_err_t esp_now_add_peer(const esp_now_peer_info_t *);
esp_err_t esp_now_send(const uint8_t *,const uint8_t *,size_t);
esp_err_t esp_now_init(void);
esp_err_t esp_now_deinit(void);
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t);
#endif
