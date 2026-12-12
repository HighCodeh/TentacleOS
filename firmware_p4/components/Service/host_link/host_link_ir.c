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

#include "host_link_ir.h"
#include "host_link_ir_files.h"
#include "esp_attr.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "host_link.h"
#include "ir.h"
#include "ir_ac_request.h"
#include "led_control.h"
#include "spi_protocol.h"
#include "sys_prio.h"

static const char *TAG = "HOST_LINK_IR";

#define IR_TX_MIN_PAYLOAD     10  // [proto u8][addr u32][cmd u32][repeat u8]
#define IR_RAW_HDR_LEN        6   // [carrier u32][count u16]
#define IR_RAW_MAX_SYMBOLS    512 // cap per IR_TX_RAW
#define IR_EXTENDED_FRAME_LEN 12
#define IR_FRAME_LEN          10  // decoded-signal wire layout (same as IR_TX)
#define IR_RX_RECV_MS         200 // poll window: bounds stop-flag latency

#define IR_AC_PAYLOAD_LEN  5
#define IR_RX_MODE_RAW     2
#define IR_DEFAULT_CARRIER 38000
#define IR_SYMBOL_BYTES    4
#define IR_PULSE_LEVEL_BIT 15

#define IR_START_WAIT_MS   2000
#define IR_CLEANUP_POLL_MS 100
// Internal stack covers nested SPI recovery, codecs and logging, not bulk RX data.
#define IR_TASK_STACK 6144
static atomic_bool s_rx_active;
static atomic_bool s_rx_run;
static atomic_bool s_tx_cleanup_pending;
static bool s_extended_frames;
static bool s_raw_frames;
EXT_RAM_BSS_ATTR static rmt_symbol_word_t s_rx_raw[IR_RAW_MAX_SYMBOLS];
EXT_RAM_BSS_ATTR static uint8_t
    s_rx_raw_frame[IR_RAW_HDR_LEN + IR_RAW_MAX_SYMBOLS * IR_SYMBOL_BYTES];
static QueueHandle_t s_rx_started;
EXT_RAM_BSS_ATTR static rmt_symbol_word_t s_raw[IR_RAW_MAX_SYMBOLS];

static uint8_t send_ac(const uint8_t *payload, uint16_t length);

// Pack an ir_data_t into the 10-byte wire layout shared by IR_TX and RX_FRAME.
static void encode_signal(const ir_data_t *d, uint8_t out[IR_EXTENDED_FRAME_LEN]) {
  out[0] = (uint8_t)d->protocol;
  memcpy(out + 1, &d->address, sizeof(uint32_t));
  memcpy(out + 5, &d->command, sizeof(uint32_t));
  out[9] = d->repeat ? 1 : 0;
  out[10] = d->extended ? 1 : 0;
  out[11] = d->nbits;
}

static void emit_raw_capture(uint32_t generation) {
  size_t count = 0;
  esp_err_t result = ir_get_last_raw(s_rx_raw, IR_RAW_MAX_SYMBOLS, &count);
  if (result != ESP_OK || count == 0 || count > IR_RAW_MAX_SYMBOLS) {
    ESP_LOGW(TAG, "Cannot copy raw IR capture");
    return;
  }
  uint32_t carrier = IR_DEFAULT_CARRIER;
  uint16_t wire_count = (uint16_t)count;
  memcpy(s_rx_raw_frame, &carrier, sizeof(carrier));
  memcpy(s_rx_raw_frame + sizeof(carrier), &wire_count, sizeof(wire_count));
  for (size_t i = 0; i < count; i++) {
    uint16_t first = s_rx_raw[i].duration0 | (s_rx_raw[i].level0 << IR_PULSE_LEVEL_BIT);
    uint16_t second = s_rx_raw[i].duration1 | (s_rx_raw[i].level1 << IR_PULSE_LEVEL_BIT);
    memcpy(s_rx_raw_frame + IR_RAW_HDR_LEN + i * IR_SYMBOL_BYTES, &first, sizeof(first));
    memcpy(s_rx_raw_frame + IR_RAW_HDR_LEN + i * IR_SYMBOL_BYTES + sizeof(first),
           &second,
           sizeof(second));
  }
  host_link_emit_stream_generation(generation,
                                   SPI_CAT_IR,
                                   SPI_ID_IR_RX_RAW_FRAME & 0xFF,
                                   s_rx_raw_frame,
                                   IR_RAW_HDR_LEN + count * IR_SYMBOL_BYTES);
}

static void ir_rx_task(void *arg) {
  const uint32_t generation = (uint32_t)(uintptr_t)arg;
  ir_data_t data;
  esp_err_t result = ir_rx_init();
  xQueueOverwrite(s_rx_started, &result);
  bool has_session = result == ESP_OK;
  while (has_session && atomic_load(&s_rx_run)) {
    ir_rx_prime();
    result = ir_receive(&data, IR_RX_RECV_MS);
    if (s_raw_frames && (result == ESP_OK || result == ESP_ERR_NOT_FOUND)) {
      emit_raw_capture(generation);
      break;
    } else if (result == ESP_OK) {
      uint8_t frame[IR_EXTENDED_FRAME_LEN];
      encode_signal(&data, frame);
      host_link_emit_stream_generation(generation,
                                       SPI_CAT_IR,
                                       SPI_ID_IR_RX_FRAME & 0xFF,
                                       frame,
                                       s_extended_frames ? IR_EXTENDED_FRAME_LEN : IR_FRAME_LEN);
    } else if (result != ESP_ERR_TIMEOUT && result != ESP_ERR_NOT_FOUND) {
      ESP_LOGW(TAG, "IR capture stopped: %s", esp_err_to_name(result));
      break;
    }
  }
  if (has_session) {
    while (ir_close() != ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(IR_CLEANUP_POLL_MS));
  }
  atomic_store(&s_rx_active, false);
  vTaskDelete(NULL);
}

void host_ir_stop_rx(void) {
  if (atomic_load(&s_tx_cleanup_pending))
    (void)host_ir_close_tx();
  if (!atomic_load(&s_rx_active))
    return;
  atomic_store(&s_rx_run, false);
  // The worker retains ownership until remote cleanup is confirmed.
  for (int i = 0; i < 20 && atomic_load(&s_rx_active); i++)
    vTaskDelay(pdMS_TO_TICKS(20));
}

uint8_t host_ir_handle(uint16_t cmd,
                       const uint8_t *payload,
                       uint16_t plen,
                       uint8_t *out,
                       uint16_t out_cap,
                       uint16_t *out_len) {
  (void)out;
  (void)out_cap;
  *out_len = 0;

  if ((cmd >= SPI_ID_IR_FILE_OPEN && cmd <= SPI_ID_IR_FILE_CLOSE) || cmd == SPI_ID_IR_FILE_RENAME)
    return host_ir_files_handle(cmd, payload, plen, out, out_cap, out_len);

  switch (cmd) {
    case SPI_ID_IR_AC_SEND:
      return send_ac(payload, plen);
    case SPI_ID_IR_TX: {
      if (host_ir_is_active())
        return SPI_STATUS_BUSY;
      if (payload == NULL || (plen != IR_TX_MIN_PAYLOAD && plen != IR_EXTENDED_FRAME_LEN))
        return SPI_STATUS_INVALID_ARG;
      ir_data_t d = {0};
      d.protocol = (ir_protocol_t)payload[0];
      memcpy(&d.address, payload + 1, sizeof(uint32_t));
      memcpy(&d.command, payload + 5, sizeof(uint32_t));
      d.repeat = payload[9] != 0;
      if (plen == IR_EXTENDED_FRAME_LEN) {
        d.extended = payload[10] != 0;
        d.nbits = payload[11];
      }
      esp_err_t r = ir_tx_init();
      if (r == ESP_OK)
        r = ir_send(&d);
      esp_err_t cleanup = host_ir_close_tx();
      if (r == ESP_OK)
        r = cleanup;
      return (r == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_IR_TX_RAW: {
      if (host_ir_is_active())
        return SPI_STATUS_BUSY;
      if (payload == NULL || plen < IR_RAW_HDR_LEN)
        return SPI_STATUS_INVALID_ARG;
      uint32_t carrier_hz = 0;
      uint16_t count = 0;
      memcpy(&carrier_hz, payload, sizeof(uint32_t));
      memcpy(&count, payload + 4, sizeof(uint16_t));
      if (count == 0 || count > IR_RAW_MAX_SYMBOLS)
        return SPI_STATUS_INVALID_ARG;
      if (plen != (uint16_t)(IR_RAW_HDR_LEN + count * sizeof(rmt_symbol_word_t)))
        return SPI_STATUS_INVALID_ARG;
      memcpy(s_raw, payload + IR_RAW_HDR_LEN, count * sizeof(rmt_symbol_word_t));
      esp_err_t r = ir_tx_init();
      if (r == ESP_OK)
        r = ir_send_raw(s_raw, count, carrier_hz);
      esp_err_t cleanup = host_ir_close_tx();
      if (r == ESP_OK)
        r = cleanup;
      return (r == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;
    }

    case SPI_ID_IR_RX_START: {
      if (atomic_load(&s_tx_cleanup_pending))
        return SPI_STATUS_BUSY;
      if (plen > 1 || (plen == 1 && (payload == NULL || payload[0] > IR_RX_MODE_RAW)))
        return SPI_STATUS_INVALID_ARG;
      if (atomic_exchange(&s_rx_active, true))
        return SPI_STATUS_BUSY;
      if (s_rx_started == NULL)
        s_rx_started = xQueueCreate(1, sizeof(esp_err_t));
      if (s_rx_started == NULL) {
        ESP_LOGE(TAG, "Cannot allocate RX startup queue");
        atomic_store(&s_rx_active, false);
        return SPI_STATUS_ERROR;
      }
      xQueueReset(s_rx_started);
      s_extended_frames = plen == 1 && payload[0] == 1;
      s_raw_frames = plen == 1 && payload[0] == IR_RX_MODE_RAW;
      atomic_store(&s_rx_run, true);
      if (xTaskCreatePinnedToCore(ir_rx_task,
                                  "ir_rx",
                                  IR_TASK_STACK,
                                  (void *)(uintptr_t)host_link_output_generation(),
                                  SYS_PRIO_SERVICE_LO,
                                  NULL,
                                  SYS_CORE_RADIO) != pdPASS) {
        atomic_store(&s_rx_run, false);
        atomic_store(&s_rx_active, false);
        return SPI_STATUS_ERROR;
      }
      esp_err_t result;
      if (xQueueReceive(s_rx_started, &result, pdMS_TO_TICKS(IR_START_WAIT_MS)) != pdTRUE ||
          result != ESP_OK) {
        atomic_store(&s_rx_run, false);
        return SPI_STATUS_ERROR;
      }
      return SPI_STATUS_OK;
    }

    case SPI_ID_IR_RX_STOP:
      host_ir_stop_rx();
      return host_ir_is_active() ? SPI_STATUS_BUSY : SPI_STATUS_OK;

    case SPI_ID_IR_TORCH_ON:
      return (ir_flash_on() == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    case SPI_ID_IR_TORCH_OFF:
      return (ir_flash_off() == ESP_OK) ? SPI_STATUS_OK : SPI_STATUS_ERROR;

    default:
      ESP_LOGW(TAG, "Unknown IR op 0x%04X", cmd);
      return SPI_STATUS_UNSUPPORTED;
  }
}

esp_err_t host_ir_close_tx(void) {
  esp_err_t result = ir_close();
  atomic_store(&s_tx_cleanup_pending, result != ESP_OK);
  return result;
}

bool host_ir_is_active(void) {
  return atomic_load(&s_rx_active) || atomic_load(&s_tx_cleanup_pending);
}

static uint8_t send_ac(const uint8_t *payload, uint16_t length) {
  if (payload == NULL || length != IR_AC_PAYLOAD_LEN || payload[1] > 1)
    return SPI_STATUS_INVALID_ARG;
  ir_ac_state_t state = {
      .protocol = (ir_ac_protocol_t)payload[0],
      .power = payload[1] != 0,
      .mode = (ir_ac_mode_t)payload[2],
      .temp_c = payload[3],
      .fan = (ir_ac_fan_t)payload[4],
  };
  const char *reason = ir_ac_request_error(&state);
  if (reason != NULL) {
    ESP_LOGW(TAG, "AC request rejected: %s", reason);
    led_signal_warning();
    return SPI_STATUS_INVALID_ARG;
  }
  if (host_ir_is_active())
    return SPI_STATUS_BUSY;
  size_t count = ir_ac_encode(&state, s_raw, IR_RAW_MAX_SYMBOLS);
  if (count == 0)
    return SPI_STATUS_INVALID_ARG;
  esp_err_t result = ir_tx_init();
  if (result == ESP_OK)
    result = ir_send_raw(s_raw, count, ir_ac_carrier_freq(state.protocol));
  esp_err_t cleanup = host_ir_close_tx();
  if (result == ESP_OK)
    result = cleanup;
  if (result != ESP_OK) {
    ESP_LOGW(TAG, "AC transmission failed: %s", esp_err_to_name(result));
    led_signal_warning();
    return SPI_STATUS_ERROR;
  }
  ESP_LOGI(TAG, "AC state transmitted: %s", ir_ac_protocol_name(state.protocol));
  led_signal_info();
  return SPI_STATUS_OK;
}
