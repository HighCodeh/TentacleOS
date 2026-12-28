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

#ifndef QM_NODE_TEST_WIFI_H
#define QM_NODE_TEST_WIFI_H
#include "qm_test_hal.h"
#define WIFI_SCAN_TYPE_PASSIVE 1
#define WIFI_SECOND_CHAN_NONE 0
typedef struct {uint8_t bssid[6],ssid[33],primary,authmode;int8_t rssi;} wifi_ap_record_t;
typedef struct {uint8_t channel;bool show_hidden;int scan_type;struct {unsigned passive;} scan_time;} wifi_scan_config_t;
esp_err_t wifi_service_node_begin(void);
esp_err_t wifi_service_node_end(void);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *,bool);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *,wifi_ap_record_t *);
esp_err_t esp_wifi_clear_ap_list(void);
esp_err_t esp_wifi_set_channel(uint8_t,int);
#endif
