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

#include "lf_rfid_rmt.h"

#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_tx.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lf_rfid.h"
#include "lf_rfid_output.h"
#include "pin_def.h"
#include "rf_frontend.h"

#define RMT_RESOLUTION_HZ     1000000U
#define RMT_DMA_SYMBOLS       2048U
#define RMT_RX_QUEUE_SLOTS    8U
#define RMT_BUFFER_SYMBOLS    (LF_RFID_RMT_MAX_PULSES / 2U)
#define RMT_BUFFER_ALIGNMENT  64U
#define RMT_QUERY_TX_SYMBOLS  48U
#define RMT_DURATION_MAX      32767U
#define RMT_RX_MIN_NS         2000U
#define RMT_RX_IDLE_NS        15000000U
#define RMT_ENCODER_CHUNK     16U
#define RMT_LEVELS_PER_SYMBOL 2U

static const char *TAG = "LF_RFID_RMT";
static portMUX_TYPE s_callback_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_owner;
static uintptr_t s_generation;
static bool s_accept_rx;
static bool s_accept_tx;
static bool s_is_copying;
static bool s_is_closing;
static bool s_has_tx_attempt;
static rmt_channel_handle_t s_rx_channel;
static rmt_channel_handle_t s_tx_channel;
static rmt_encoder_handle_t s_encoder;
static rmt_symbol_word_t *s_rx_symbols;
static rmt_symbol_word_t *s_tx_symbols;
static lf_rfid_rmt_mode_t s_mode;
static bool s_rx_enabled;
static bool s_tx_enabled;
static bool s_has_claim;
static bool s_rx_submitted;
static bool s_tx_submitted;
static bool s_has_rx_done;
static bool s_has_tx_done;
static bool s_has_rx_error;
static rmt_symbol_word_t *s_rx_queue;
static size_t s_rx_counts[RMT_RX_QUEUE_SLOTS];
static size_t s_rx_read;
static size_t s_rx_write;
static size_t s_rx_pending;
static size_t s_rx_cursor;

static bool is_owner(void);
static bool
receive_done(rmt_channel_handle_t channel, const rmt_rx_done_event_data_t *event, void *arg);
static bool
transmit_done(rmt_channel_handle_t channel, const rmt_tx_done_event_data_t *event, void *arg);
static size_t encode_symbols(const void *data,
                             size_t data_size,
                             size_t written,
                             size_t available,
                             rmt_symbol_word_t *out_symbols,
                             bool *out_done,
                             void *arg);
static esp_err_t pack_pulses(const lf_rfid_rmt_pulse_t *pulses, size_t count, size_t *out_symbols);

esp_err_t lf_rfid_rmt_open(lf_rfid_rmt_mode_t mode) {
#if CONFIG_RMT_RX_ISR_CACHE_SAFE || CONFIG_RMT_TX_ISR_CACHE_SAFE
  return ESP_ERR_NOT_SUPPORTED;
#endif
  if (mode >= LF_RFID_RMT_MODE_COUNT || (int)mode < 0) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!rf_frontend_can_access(RF_FRONTEND_LF_125KHZ) || lf_rfid_field_is_paused()) {
    return ESP_ERR_INVALID_STATE;
  }
  TaskHandle_t caller = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_callback_lock);
  if (s_owner != NULL || caller == NULL) {
    portEXIT_CRITICAL(&s_callback_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_owner = caller;
  if (++s_generation == 0)
    ++s_generation;
  void *context = (void *)s_generation;
  portEXIT_CRITICAL(&s_callback_lock);
  s_mode = mode;
  s_is_closing = false;
  s_has_tx_attempt = false;
  esp_err_t error = mode != LF_RFID_RMT_RECEIVE && lf_rfid_field_is_on()
                        ? ESP_ERR_INVALID_STATE
                        : rf_frontend_claim(RF_FRONTEND_LF_125KHZ);
  if (error != ESP_OK) {
    portENTER_CRITICAL(&s_callback_lock);
    s_owner = NULL;
    portEXIT_CRITICAL(&s_callback_lock);
    return error;
  }
  s_has_claim = true;
  if (mode == LF_RFID_RMT_RECEIVE || mode == LF_RFID_RMT_QUERY) {
    s_rx_symbols = heap_caps_aligned_alloc(RMT_BUFFER_ALIGNMENT,
                                           RMT_DMA_SYMBOLS * sizeof(*s_rx_symbols),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_rx_symbols == NULL) {
      ESP_LOGE(TAG, "RMT RX allocation failed");
      error = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    s_rx_queue = heap_caps_malloc(RMT_RX_QUEUE_SLOTS * RMT_DMA_SYMBOLS * sizeof(*s_rx_queue),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_rx_queue == NULL) {
      ESP_LOGE(TAG, "RX queue allocation failed");
      error = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    const rmt_rx_channel_config_t config = {
        .gpio_num = GPIO_RFID_LF_DATA_PIN,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = RMT_DMA_SYMBOLS,
        .flags.with_dma = true,
    };
    error = rmt_new_rx_channel(&config, &s_rx_channel);
    if (error == ESP_OK) {
      const rmt_rx_event_callbacks_t callbacks = {.on_recv_done = receive_done};
      error = rmt_rx_register_event_callbacks(s_rx_channel, &callbacks, context);
    }
    if (error != ESP_OK)
      goto cleanup;
  }
  if (mode != LF_RFID_RMT_RECEIVE) {
    size_t capacity = mode == LF_RFID_RMT_QUERY ? LF_RFID_RMT_QUERY_PULSES / RMT_LEVELS_PER_SYMBOL
                                                : RMT_BUFFER_SYMBOLS;
    s_tx_symbols = heap_caps_aligned_alloc(RMT_BUFFER_ALIGNMENT,
                                           capacity * sizeof(*s_tx_symbols),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_tx_symbols == NULL) {
      ESP_LOGE(TAG, "RMT TX allocation failed");
      error = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    error = gpio_set_level(GPIO_RFID_LF_COIL_PIN, 0);
    if (error == ESP_OK) {
      error = gpio_set_level(GPIO_RFID_LF_MOD_PIN, 0);
    }
    if (error != ESP_OK) {
      goto cleanup;
    }
    const rmt_tx_channel_config_t config = {
        .gpio_num = mode == LF_RFID_RMT_EMULATE ? GPIO_RFID_LF_MOD_PIN : GPIO_RFID_LF_COIL_PIN,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = mode == LF_RFID_RMT_QUERY ? RMT_QUERY_TX_SYMBOLS : RMT_DMA_SYMBOLS,
        .trans_queue_depth = 1,
        .flags.with_dma = mode != LF_RFID_RMT_QUERY,
    };
    error = rmt_new_tx_channel(&config, &s_tx_channel);
    if (error == ESP_OK && mode != LF_RFID_RMT_EMULATE) {
      const rmt_carrier_config_t carrier = {
          .frequency_hz = LF_RFID_NOMINAL_HZ,
          .duty_cycle = 0.5f,
      };
      error = rmt_apply_carrier(s_tx_channel, &carrier);
    }
    if (error == ESP_OK) {
      const rmt_tx_event_callbacks_t callbacks = {.on_trans_done = transmit_done};
      error = rmt_tx_register_event_callbacks(s_tx_channel, &callbacks, context);
    }
    if (error == ESP_OK) {
      const rmt_simple_encoder_config_t encoder = {
          .callback = encode_symbols,
          .min_chunk_size = RMT_ENCODER_CHUNK,
      };
      error = rmt_new_simple_encoder(&encoder, &s_encoder);
    }
  }
  if (error == ESP_OK && s_rx_channel != NULL) {
    error = rmt_enable(s_rx_channel);
    s_rx_enabled = error == ESP_OK;
  }
  if (error == ESP_OK && s_tx_channel != NULL) {
    error = rmt_enable(s_tx_channel);
    s_tx_enabled = error == ESP_OK;
  }
  if (error == ESP_OK) {
    return ESP_OK;
  }
cleanup: {
  esp_err_t close_error = lf_rfid_rmt_close();
  if (close_error != ESP_OK) {
    ESP_LOGE(TAG, "Startup failed; cleanup retained: %s", esp_err_to_name(close_error));
  }
}
  return error;
}

esp_err_t lf_rfid_rmt_receive_start(void) {
  if (!is_owner() || !s_rx_enabled || s_rx_submitted || s_has_tx_attempt ||
      rf_frontend_is_lf_shutting_down()) {
    return ESP_ERR_INVALID_STATE;
  }
  portENTER_CRITICAL(&s_callback_lock);
  s_has_rx_done = false;
  s_has_rx_error = false;
  s_rx_read = s_rx_write = s_rx_pending = 0;
  s_accept_rx = true;
  portEXIT_CRITICAL(&s_callback_lock);
  s_rx_cursor = 0;
  const rmt_receive_config_t config = {
      .signal_range_min_ns = RMT_RX_MIN_NS,
      .signal_range_max_ns = RMT_RX_IDLE_NS,
      .flags.en_partial_rx = true,
  };
  esp_err_t error =
      rmt_receive(s_rx_channel, s_rx_symbols, RMT_DMA_SYMBOLS * sizeof(*s_rx_symbols), &config);
  if (error != ESP_OK) {
    portENTER_CRITICAL(&s_callback_lock);
    s_accept_rx = false;
    portEXIT_CRITICAL(&s_callback_lock);
    s_is_closing = true;
  }
  s_rx_submitted = error == ESP_OK;
  return error;
}

esp_err_t lf_rfid_rmt_receive_read(lf_rfid_rmt_pulse_t *out_pulses,
                                   size_t capacity,
                                   size_t *out_count,
                                   bool *out_complete) {
  if (out_pulses == NULL || out_count == NULL || out_complete == NULL || capacity == 0 ||
      capacity > LF_RFID_RMT_MAX_PULSES) {
    return ESP_ERR_INVALID_ARG;
  }
  *out_count = 0;
  *out_complete = false;
  if (!is_owner() || !s_rx_enabled || !s_rx_submitted ||
      (s_mode == LF_RFID_RMT_QUERY && !s_has_tx_attempt)) {
    return ESP_ERR_INVALID_STATE;
  }
  portENTER_CRITICAL(&s_callback_lock);
  bool is_done = s_has_rx_done;
  bool has_error = s_has_rx_error;
  size_t pending = s_rx_pending;
  size_t slot = s_rx_read;
  portEXIT_CRITICAL(&s_callback_lock);
  if (has_error)
    return ESP_ERR_INVALID_RESPONSE;
  if (pending == 0) {
    if (!is_done)
      return ESP_ERR_NOT_FINISHED;
    s_rx_submitted = false;
    if (s_mode == LF_RFID_RMT_QUERY)
      s_has_tx_attempt = false;
    *out_complete = true;
    return ESP_OK;
  }
  size_t count = s_rx_counts[slot];
  while (*out_count < capacity && s_rx_cursor < count * RMT_LEVELS_PER_SYMBOL) {
    rmt_symbol_word_t word =
        s_rx_queue[slot * RMT_DMA_SYMBOLS + s_rx_cursor / RMT_LEVELS_PER_SYMBOL];
    bool is_second = (s_rx_cursor++ % RMT_LEVELS_PER_SYMBOL) != 0;
    uint32_t duration = is_second ? word.duration1 : word.duration0;
    if (duration == 0)
      continue;
    out_pulses[*out_count].duration_us = duration;
    out_pulses[*out_count].level = is_second ? word.level1 : word.level0;
    (*out_count)++;
  }
  if (s_rx_cursor == count * RMT_LEVELS_PER_SYMBOL) {
    s_rx_cursor = 0;
    portENTER_CRITICAL(&s_callback_lock);
    s_rx_read = (s_rx_read + 1U) % RMT_RX_QUEUE_SLOTS;
    s_rx_pending--;
    is_done = s_has_rx_done && s_rx_pending == 0;
    has_error = s_has_rx_error;
    portEXIT_CRITICAL(&s_callback_lock);
    if (has_error) {
      *out_count = 0;
      return ESP_ERR_INVALID_RESPONSE;
    }
    if (is_done) {
      s_rx_submitted = false;
      if (s_mode == LF_RFID_RMT_QUERY)
        s_has_tx_attempt = false;
      *out_complete = true;
    }
  }
  return ESP_OK;
}

esp_err_t lf_rfid_rmt_transmit(const lf_rfid_rmt_pulse_t *pulses, size_t count) {
  if (!is_owner() || !s_tx_enabled || s_has_tx_attempt ||
      (s_mode == LF_RFID_RMT_QUERY && !s_rx_submitted) || rf_frontend_is_lf_shutting_down()) {
    return ESP_ERR_INVALID_STATE;
  }
  size_t symbols = 0;
  esp_err_t error = pack_pulses(pulses, count, &symbols);
  if (error != ESP_OK) {
    return error;
  }
  if (rf_frontend_is_lf_shutting_down())
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_callback_lock);
  if (s_mode == LF_RFID_RMT_QUERY &&
      (!s_accept_rx || s_has_rx_error || s_is_copying || s_rx_pending)) {
    portEXIT_CRITICAL(&s_callback_lock);
    return ESP_ERR_INVALID_STATE;
  }
  s_has_tx_done = false;
  s_accept_tx = true;
  portEXIT_CRITICAL(&s_callback_lock);
  const rmt_transmit_config_t config = {.flags.queue_nonblocking = true};
  s_has_tx_attempt = true;
  error =
      rmt_transmit(s_tx_channel, s_encoder, s_tx_symbols, symbols * sizeof(*s_tx_symbols), &config);
  s_tx_submitted = error == ESP_OK;
  if (error != ESP_OK && s_mode == LF_RFID_RMT_QUERY)
    s_is_closing = true;
  return error;
}

esp_err_t lf_rfid_rmt_transmit_status(bool *out_done) {
  if (out_done == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  *out_done = false;
  if (!is_owner() || !s_tx_enabled || !s_tx_submitted) {
    return ESP_ERR_INVALID_STATE;
  }
  portENTER_CRITICAL(&s_callback_lock);
  *out_done = s_has_tx_done;
  portEXIT_CRITICAL(&s_callback_lock);
  if (*out_done) {
    esp_err_t error = rmt_tx_wait_all_done(s_tx_channel, 0);
    if (error != ESP_OK) {
      *out_done = false;
      return error;
    }
    s_tx_submitted = false;
  }
  return ESP_OK;
}

esp_err_t lf_rfid_rmt_close(void) {
  portENTER_CRITICAL(&s_callback_lock);
  TaskHandle_t owner = s_owner;
  portEXIT_CRITICAL(&s_callback_lock);
  if (owner == NULL) {
    return ESP_OK;
  }
  if (owner != xTaskGetCurrentTaskHandle() || !rf_frontend_can_access(RF_FRONTEND_LF_125KHZ)) {
    return ESP_ERR_INVALID_STATE;
  }
  s_is_closing = true;
  portENTER_CRITICAL(&s_callback_lock);
  s_accept_rx = false;
  s_accept_tx = false;
  bool is_copying = s_is_copying;
  portEXIT_CRITICAL(&s_callback_lock);
  if (is_copying)
    return ESP_ERR_NOT_FINISHED;
  if (s_tx_enabled) {
    esp_err_t error = rmt_disable(s_tx_channel);
    if (error != ESP_OK) {
      return error;
    }
    s_tx_enabled = false;
  }
  if (s_rx_enabled) {
    esp_err_t error = rmt_disable(s_rx_channel);
    if (error != ESP_OK) {
      return error;
    }
    s_rx_enabled = false;
  }
  if (s_tx_channel != NULL) {
    esp_err_t error = rmt_del_channel(s_tx_channel);
    if (error != ESP_OK) {
      return error;
    }
    s_tx_channel = NULL;
  }
  if (s_rx_channel != NULL) {
    esp_err_t error = rmt_del_channel(s_rx_channel);
    if (error != ESP_OK) {
      return error;
    }
    s_rx_channel = NULL;
  }
  if (s_encoder != NULL) {
    esp_err_t error = rmt_del_encoder(s_encoder);
    if (error != ESP_OK) {
      return error;
    }
    s_encoder = NULL;
  }
  if (s_mode != LF_RFID_RMT_RECEIVE) {
    esp_err_t coil = lf_rfid_output_restore_low(GPIO_RFID_LF_COIL_PIN);
    esp_err_t load = lf_rfid_output_restore_low(GPIO_RFID_LF_MOD_PIN);
    if (coil != ESP_OK || load != ESP_OK)
      return coil != ESP_OK ? coil : load;
  }
  free(s_rx_queue);
  s_rx_queue = NULL;
  free(s_rx_symbols);
  s_rx_symbols = NULL;
  free(s_tx_symbols);
  s_tx_symbols = NULL;
  // A receiving session may still share the LEDC claim.
  if (s_has_claim && !lf_rfid_field_is_on() && !lf_rfid_field_is_paused()) {
    rf_frontend_release(RF_FRONTEND_LF_125KHZ);
  }
  s_has_claim = false;
  s_rx_submitted = false;
  s_tx_submitted = false;
  portENTER_CRITICAL(&s_callback_lock);
  s_owner = NULL;
  portEXIT_CRITICAL(&s_callback_lock);
  return ESP_OK;
}

static bool is_owner(void) {
  portENTER_CRITICAL(&s_callback_lock);
  TaskHandle_t owner = s_owner;
  portEXIT_CRITICAL(&s_callback_lock);
  return owner != NULL && owner == xTaskGetCurrentTaskHandle() && !s_is_closing &&
         rf_frontend_can_access(RF_FRONTEND_LF_125KHZ);
}

static bool
receive_done(rmt_channel_handle_t channel, const rmt_rx_done_event_data_t *event, void *arg) {
  portENTER_CRITICAL_ISR(&s_callback_lock);
  if (!s_accept_rx || (uintptr_t)arg != s_generation || channel != s_rx_channel) {
    portEXIT_CRITICAL_ISR(&s_callback_lock);
    return false;
  }
  if (event == NULL || s_is_copying || s_rx_pending == RMT_RX_QUEUE_SLOTS) {
    s_accept_rx = false;
    s_has_rx_error = true;
    portEXIT_CRITICAL_ISR(&s_callback_lock);
    return false;
  }
  size_t slot = s_rx_write;
  s_is_copying = true;
  portEXIT_CRITICAL_ISR(&s_callback_lock);

  // Pin the buffers until publication without holding a spinlock across a DMA block copy.
  uintptr_t first = (uintptr_t)s_rx_symbols;
  uintptr_t incoming = (uintptr_t)event->received_symbols;
  bool has_error = event->num_symbols > RMT_DMA_SYMBOLS || incoming < first ||
                   (incoming - first) % sizeof(*s_rx_symbols) != 0 ||
                   incoming - first > RMT_DMA_SYMBOLS * sizeof(*s_rx_symbols) ||
                   event->num_symbols * sizeof(*s_rx_symbols) >
                       RMT_DMA_SYMBOLS * sizeof(*s_rx_symbols) - (incoming - first);
  if (!has_error && event->num_symbols != 0) {
    memcpy(s_rx_queue + slot * RMT_DMA_SYMBOLS,
           event->received_symbols,
           event->num_symbols * sizeof(*s_rx_symbols));
  }
  portENTER_CRITICAL_ISR(&s_callback_lock);
  s_is_copying = false;
  if (has_error) {
    s_has_rx_error = true;
    s_accept_rx = false;
  } else if (s_accept_rx) {
    s_rx_counts[slot] = event->num_symbols;
    s_rx_write = (slot + 1U) % RMT_RX_QUEUE_SLOTS;
    s_rx_pending++;
    s_has_rx_done = event->flags.is_last;
    if (s_has_rx_done)
      s_accept_rx = false;
  }
  portEXIT_CRITICAL_ISR(&s_callback_lock);
  return false;
}

static bool
transmit_done(rmt_channel_handle_t channel, const rmt_tx_done_event_data_t *event, void *arg) {
  (void)event;
  portENTER_CRITICAL_ISR(&s_callback_lock);
  if (s_accept_tx && (uintptr_t)arg == s_generation && channel == s_tx_channel) {
    s_has_tx_done = true;
    s_accept_tx = false;
  }
  portEXIT_CRITICAL_ISR(&s_callback_lock);
  return false;
}

static size_t encode_symbols(const void *data,
                             size_t data_size,
                             size_t written,
                             size_t available,
                             rmt_symbol_word_t *out_symbols,
                             bool *out_done,
                             void *arg) {
  (void)arg;
  const rmt_symbol_word_t *symbols = data;
  size_t count = data_size / sizeof(*symbols);
  size_t produced = 0;
  bool is_repeating = s_mode == LF_RFID_RMT_EMULATE;
  while (produced < available && (is_repeating || written + produced < count)) {
    out_symbols[produced] = symbols[(written + produced) % count];
    produced++;
  }
  *out_done = !is_repeating && written + produced == count;
  return produced;
}

static esp_err_t pack_pulses(const lf_rfid_rmt_pulse_t *pulses, size_t count, size_t *out_symbols) {
  size_t capacity = s_mode == LF_RFID_RMT_QUERY ? LF_RFID_RMT_QUERY_PULSES : LF_RFID_RMT_MAX_PULSES;
  if (pulses == NULL || count == 0 || count > capacity) {
    return ESP_ERR_INVALID_ARG;
  }
  size_t half = 0;
  memset(s_tx_symbols, 0, (capacity / RMT_LEVELS_PER_SYMBOL) * sizeof(*s_tx_symbols));
  for (size_t i = 0; i < count; i++) {
    uint32_t remaining = pulses[i].duration_us;
    if (remaining == 0) {
      return ESP_ERR_INVALID_ARG;
    }
    while (remaining != 0) {
      if (half >= capacity) {
        return ESP_ERR_INVALID_SIZE;
      }
      uint32_t duration = remaining > RMT_DURATION_MAX ? RMT_DURATION_MAX : remaining;
      rmt_symbol_word_t *word = &s_tx_symbols[half / RMT_LEVELS_PER_SYMBOL];
      if (half++ % RMT_LEVELS_PER_SYMBOL == 0) {
        word->duration0 = duration;
        word->level0 = pulses[i].level;
      } else {
        word->duration1 = duration;
        word->level1 = pulses[i].level;
      }
      remaining -= duration;
    }
  }
  if (half % RMT_LEVELS_PER_SYMBOL != 0 && s_mode == LF_RFID_RMT_EMULATE) {
    rmt_symbol_word_t *word = &s_tx_symbols[half / RMT_LEVELS_PER_SYMBOL];
    if (word->duration0 <= 1) {
      return ESP_ERR_INVALID_ARG;
    }
    word->duration0--;
    word->duration1 = 1;
    word->level1 = word->level0;
  }
  *out_symbols = (half + 1U) / RMT_LEVELS_PER_SYMBOL;
  return ESP_OK;
}
