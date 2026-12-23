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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "rfid_config_fixture.h"
#include "rfid_rmt_fake.h"
#include "rfid_service.h"
#include "lf_rfid.h"
#include "freertos/task.h"

static rfid_operation_t s_requested = RFID_OPERATION_COUNT;
static bool s_reserved, s_claimed, s_rx_enabled, s_tx_enabled;
static bool s_shutdown;
static unsigned s_query, s_rx_calls;
static int s_rx, s_tx, s_encoder;
static rmt_rx_event_callbacks_t s_receive;
static rmt_tx_event_callbacks_t s_send;
static rmt_simple_encoder_config_t s_encode;
static void *s_rx_arg, *s_tx_arg;
static rmt_symbol_word_t *s_dma;

#define RFID_RMT_QUERY_TX_BYTES 256U

void rfid_diagnostic_idle(void);

void rfid_diagnostic_no_field(void) {
  assert(s_requested == RFID_OPERATION_SIGNAL && !s_reserved && !s_claimed && !s_rx_calls);
  assert(!lf_rfid_field_is_on() && !s_dma && !s_rx_enabled && !s_tx_enabled);
  s_requested = RFID_OPERATION_COUNT;
}

void rfid_diagnostic_expect(rfid_operation_t operation) {
  assert(operation == RFID_OPERATION_CONFIG || operation == RFID_OPERATION_READ ||
         operation == RFID_OPERATION_SIGNAL ||
         rfid_service_is_measurement(operation));
  assert(s_requested == RFID_OPERATION_COUNT && !s_reserved && !s_claimed && !lf_rfid_field_is_on() && !s_dma);
  s_requested = operation;
  s_rx_calls = 0;
}

void *xTaskGetCurrentTaskHandle(void) { return &s_requested; }
void *heap_caps_aligned_alloc(size_t alignment, size_t size, unsigned caps) {
  assert(s_claimed && alignment == 64 && caps == 3 &&
         (size == 8192 || size == 64 || size == RFID_RMT_QUERY_TX_BYTES));
  return aligned_alloc(alignment, size);
}

void rf_frontend_begin_lf_shutdown(void) { s_shutdown = true; }
bool rf_frontend_is_lf_shutting_down(void) { return s_shutdown; }
int rf_frontend_reserve(int mode) {
  assert(!s_shutdown && mode == 1 && s_requested != RFID_OPERATION_COUNT && !s_reserved);
  s_reserved = true;
  return ESP_OK;
}
int rf_frontend_unreserve(int mode) {
  assert(mode == 1 && s_reserved && !s_claimed && !lf_rfid_field_is_on() && !s_rx_enabled && !s_tx_enabled);
  assert(s_requested != RFID_OPERATION_COUNT && s_rx_calls == !rfid_service_is_measurement(s_requested) && !s_dma);
  rfid_diagnostic_idle();
  s_reserved = false;
  s_requested = RFID_OPERATION_COUNT;
  return ESP_OK;
}
bool rf_frontend_can_access(int mode) { assert(mode == 1);return s_reserved || s_shutdown; }
bool rf_frontend_owns_reservation(int mode) { assert(mode == 1);return s_reserved; }
int rf_frontend_claim(int mode) {
  assert(!s_shutdown && rf_frontend_can_access(mode));
  assert(!s_claimed || ((s_requested == RFID_OPERATION_SIGNAL || s_requested == RFID_OPERATION_READ) &&
                        s_rx_enabled && !s_tx_enabled));
  s_claimed = true;
  return ESP_OK;
}
void rf_frontend_release(int mode) {
  assert(rf_frontend_can_access(mode) && s_claimed);
  s_claimed = false;
}
int rf_frontend_get_mode(void) {return s_claimed?1:0;}

void rfid_diagnostic_window(unsigned ms, bool active, int *pulses, uint32_t *edges) {
  assert(s_reserved && s_claimed && ms == 100 && !s_rx_enabled && !s_tx_enabled);
  assert(s_requested == (active ? RFID_OPERATION_TUNE : RFID_OPERATION_FIELD));
  if (active) {
    uint32_t hz = lf_rfid_field_frequency();
    assert(hz == 123457 || hz == 125000);
    *pulses = hz == 123457 ? 12339 : 12499;
  } else {
    static unsigned s_passive_windows;
    *pulses = ++s_passive_windows == 3 ? 42500 : 18001;
  }
  *edges = active ? 7 : 3;
  vTaskDelay(ms);
}
int gpio_set_level(int pin, int level) {
  assert(s_requested == RFID_OPERATION_CONFIG && !level && (pin == 2 || pin == 11));
  return ESP_OK;
}
int gpio_set_direction(int pin, int mode) { assert(mode == 1);return gpio_set_level(pin, 0); }
int gpio_set_pull_mode(int pin, int mode) {
  assert(s_requested == RFID_OPERATION_CONFIG && mode == 2 && (pin == 2 || pin == 11));
  return ESP_OK;
}

int rmt_new_rx_channel(const rmt_rx_channel_config_t *cfg, void **out) {
  assert(s_claimed && cfg->flags.with_dma && cfg->gpio_num == 16 && !s_rx_enabled);
  *out = &s_rx;
  return ESP_OK;
}
int rmt_new_tx_channel(const rmt_tx_channel_config_t *cfg, void **out) {
  assert(s_requested == RFID_OPERATION_CONFIG && s_claimed && !s_tx_enabled);
  assert(!cfg->flags.with_dma && cfg->gpio_num == 2 && cfg->trans_queue_depth == 1);
  *out = &s_tx;
  return ESP_OK;
}
int rmt_rx_register_event_callbacks(void *c, const rmt_rx_event_callbacks_t *cb, void *arg) {
  assert(c == &s_rx);
  s_receive = *cb;s_rx_arg = arg;
  return ESP_OK;
}
int rmt_tx_register_event_callbacks(void *c, const rmt_tx_event_callbacks_t *cb, void *arg) {
  assert(c == &s_tx);
  s_send = *cb;s_tx_arg = arg;
  return ESP_OK;
}
int rmt_new_simple_encoder(const rmt_simple_encoder_config_t *cfg, void **out) {
  s_encode = *cfg;*out = &s_encoder;
  return ESP_OK;
}
int rmt_apply_carrier(void *c, const rmt_carrier_config_t *cfg) {
  assert(c == &s_tx && cfg->frequency_hz == 125000 && cfg->duty_cycle == 0.5f);
  return ESP_OK;
}
int rmt_enable(void *c) {
  if (c == &s_tx) {assert(!s_tx_enabled);s_tx_enabled = true;}
  else {assert(c == &s_rx && !s_rx_enabled);s_rx_enabled = true;}
  return ESP_OK;
}
int rmt_disable(void *c) {
  if (c == &s_tx) {assert(s_tx_enabled);s_tx_enabled = false;}
  else {assert(c == &s_rx && s_rx_enabled);s_rx_enabled = false;}
  return ESP_OK;
}
int rmt_del_channel(void *c) {
  assert(!s_tx_enabled && !s_rx_enabled);
  if (c == &s_rx) s_dma = NULL;
  else assert(c == &s_tx);
  return ESP_OK;
}
int rmt_del_encoder(void *e) { assert(e == &s_encoder && !s_tx_enabled);return ESP_OK; }
int rmt_tx_wait_all_done(void *c, int ms) { assert(c == &s_tx && !ms);return ESP_OK; }

static void emit(size_t start, size_t count, bool final) {
  rmt_rx_done_event_data_t event = {.received_symbols = s_dma + start,
      .num_symbols = count, .flags.is_last = final};
  assert(!s_receive.on_recv_done(&s_rx, &event, s_rx_arg));
}

int rmt_receive(void *c, void *data, size_t size, const rmt_receive_config_t *cfg) {
  assert(c == &s_rx && s_rx_enabled && !s_dma && size == 8192 && cfg->flags.en_partial_rx);
  assert(!s_rx_calls++);
  s_dma = data;
  if (s_requested == RFID_OPERATION_READ) {
    // An unmodulated test pattern crosses the signal threshold twice in one RX batch.
    assert(lf_rfid_field_is_on() && !s_tx_enabled);
    for (unsigned i = 0; i < 128; i++) {
      s_dma[i] = (rmt_symbol_word_t){.duration0=20, .level0=1, .duration1=i < 64 ? 20 : 200};
    }
    emit(0, 128, false);
  } else if (s_requested == RFID_OPERATION_SIGNAL) {
    assert(lf_rfid_field_is_on() && !s_tx_enabled);
    s_dma[0] = (rmt_symbol_word_t){.duration0=127, .level0=1, .duration1=128};
    s_dma[1] = (rmt_symbol_word_t){.duration0=511, .level0=1, .duration1=512};
    emit(0, 2, false);
  }
  return ESP_OK;
}

int rmt_transmit(void *c, void *encoder, const void *data, size_t size,
                 const rmt_transmit_config_t *cfg) {
  assert(s_requested == RFID_OPERATION_CONFIG && !lf_rfid_field_is_on() && s_dma && s_rx_enabled && s_tx_enabled);
  assert(c == &s_tx && encoder == &s_encoder && cfg->flags.queue_nonblocking && data != s_dma);
  rmt_symbol_word_t tx[24];
  bool done = false;
  size_t encoded = s_encode.callback(data, size, 0, 24, tx, &done, NULL);
  assert(done && encoded == 12 && tx[0].level0 && tx[0].duration0 == 8000);
  assert(!tx[0].level1 && tx[0].duration1 == 440);
  assert(tx[11].level0 && tx[11].duration0 == 31000 && !tx[11].duration1);
  assert(++s_query <= 3);
  if (s_query != 3) {
    lf_rfid_rmt_pulse_t p[110];
    size_t n = config_response(p, 32, true, 0x12008F, s_query == 1 ? -1 : 23, false, false);
    memset(s_dma, 0, 8192);
    s_dma[0] = (rmt_symbol_word_t){.duration0=120, .duration1=586, .level1=1};
    for (size_t i = 0; i < n; i++) {
      rmt_symbol_word_t *word = &s_dma[1 + i / 2];
      if (i % 2) {word->level1=p[i].level;word->duration1=p[i].duration_us;}
      else {word->level0=p[i].level;word->duration0=p[i].duration_us;}
    }
    emit(0, 5, false);
    assert(!s_send.on_trans_done(c, NULL, s_tx_arg));
    emit(5, 1 + (n + 1) / 2 - 5, true);
  } else {
    assert(!s_send.on_trans_done(c, NULL, s_tx_arg));
  }
  return ESP_OK;
}
