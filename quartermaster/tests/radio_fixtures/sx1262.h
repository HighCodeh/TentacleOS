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

#ifndef QM_TEST_SX1262_H
#define QM_TEST_SX1262_H
#include "qm_test_hal.h"
#define SX1262_LORA_BW_250 5
#define SX1262_LORA_BW_125 4
typedef struct {int unused;} sx1262_hal_t;
typedef struct {uint32_t frequency_hz;unsigned sf,bw,cr,preamble_len,sync_word;bool is_crc_on,is_public_network;int tx_power_dbm;sx1262_hal_t hal;} sx1262_config_t;
typedef struct {uint16_t nb_crc_error,nb_header_error;} sx1262_stats_t;
typedef struct {uint8_t len,buf[255];int16_t rssi_pkt_dbm;int8_t snr_pkt_db;bool has_crc_error,has_header_error;} sx1262_packet_t;
esp_err_t sx1262_hal_create(sx1262_hal_t *);
esp_err_t sx1262_hal_destroy(void);
esp_err_t sx1262_init(const sx1262_config_t *);
esp_err_t sx1262_start(void);
esp_err_t sx1262_receive_continuous(void);
esp_err_t sx1262_deinit(void);
esp_err_t sx1262_get_stats(sx1262_stats_t *);
esp_err_t sx1262_get_packet(sx1262_packet_t *);
#endif
