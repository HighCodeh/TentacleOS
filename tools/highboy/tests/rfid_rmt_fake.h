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

#ifndef RFID_RMT_FAKE_H
#define RFID_RMT_FAKE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {uint32_t duration0:15,level0:1,duration1:15,level1:1;} rmt_symbol_word_t;
typedef void *rmt_channel_handle_t;
typedef void *rmt_encoder_handle_t;
#define RMT_CLK_SRC_DEFAULT 0
typedef struct {int gpio_num,clk_src;unsigned resolution_hz,mem_block_symbols,trans_queue_depth;struct{bool with_dma;}flags;} rmt_rx_channel_config_t;
typedef rmt_rx_channel_config_t rmt_tx_channel_config_t;
typedef struct {unsigned frequency_hz;float duty_cycle;} rmt_carrier_config_t;
typedef struct {rmt_symbol_word_t *received_symbols;size_t num_symbols;struct{bool is_last;}flags;} rmt_rx_done_event_data_t;
typedef struct {int unused;} rmt_tx_done_event_data_t;
typedef struct {bool(*on_recv_done)(void*,const rmt_rx_done_event_data_t*,void*);}rmt_rx_event_callbacks_t;
typedef struct {bool(*on_trans_done)(void*,const rmt_tx_done_event_data_t*,void*);}rmt_tx_event_callbacks_t;
typedef struct {size_t(*callback)(const void*,size_t,size_t,size_t,rmt_symbol_word_t*,bool*,void*);size_t min_chunk_size;} rmt_simple_encoder_config_t;
typedef struct {unsigned signal_range_min_ns,signal_range_max_ns;struct{bool en_partial_rx;}flags;}rmt_receive_config_t;
typedef struct {struct{bool queue_nonblocking;}flags;}rmt_transmit_config_t;
int rmt_new_rx_channel(const rmt_rx_channel_config_t*,void**);
int rmt_new_tx_channel(const rmt_tx_channel_config_t*,void**);
int rmt_rx_register_event_callbacks(void*,const rmt_rx_event_callbacks_t*,void*);
int rmt_tx_register_event_callbacks(void*,const rmt_tx_event_callbacks_t*,void*);
int rmt_new_simple_encoder(const rmt_simple_encoder_config_t*,void**);
int rmt_apply_carrier(void*,const rmt_carrier_config_t*);
int rmt_enable(void*);int rmt_disable(void*);int rmt_del_channel(void*);int rmt_del_encoder(void*);
int rmt_receive(void*,void*,size_t,const rmt_receive_config_t*);
int rmt_transmit(void*,void*,const void*,size_t,const rmt_transmit_config_t*);
int rmt_tx_wait_all_done(void*,int);
#endif
