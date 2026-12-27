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

#include "spi_bridge.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_attr.h"
#include "led_control.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"

#include "spi_bridge_phy.h"
#include "spi_timeouts.h"

static const char *TAG = "SPI_BRIDGE_P4";

#define SPI_STREAM_TASK_STACK 16384
#define SPI_MUTEX_TIMEOUT_MS  50
#define SPI_STREAM_POLL_MS    10
#define SPI_STREAM_IDLE_MS    20
#define SPI_STREAM_YIELD_MS   1
#define SPI_IRQ_WAIT_MS       100
#define SPI_STREAM_CB_SLOTS   4

// POLL-mode handshake: re-clock the bus until the slave answers. The first few
// tries spin tight (low latency for fast commands); after that we yield so a
// long slave op (e.g. a ~27 s WiFi scan) does not hog the CPU.
#define SPI_POLL_FAST_TRIES 4
#define SPI_POLL_FAST_US    150
#define SPI_POLL_SLOW_MS    2
// Wait before the first response poll so the slave has time to finish processing
// the command and arm its TX. Clocking the bus while the slave is still between
// its RX and TX transactions (a longer window for payload-carrying commands like
// OTA_DATA) desyncs it, and the response is then read as garbage for the whole
// timeout - which was making the C5 OTA fall back to slow per-chunk resyncs.
#define SPI_POLL_PREWAIT_US         400
#define SPI_CACHED_REQUEST_RETRY_US 20000

// All transport state and DMA scratch are owned by the bridge mutex.
static uint64_t s_master_session;
static uint64_t s_slave_session;
static uint32_t s_transaction;
static bool s_transport_ready;
static bool s_peer_may_sleep;
static int64_t s_recovery_quiet_until;
static EXT_RAM_BSS_ATTR uint8_t s_wire_tx[SPI_TRANSPORT_STREAM_SIZE];
static EXT_RAM_BSS_ATTR uint8_t s_wire_rx[SPI_TRANSPORT_STREAM_SIZE];
static EXT_RAM_BSS_ATTR uint8_t s_cached_request[SPI_TRANSPORT_STREAM_SIZE];
static bool s_can_retry_request;
static size_t s_cached_request_size;

typedef struct {
  uint32_t raw_zero, raw_ones, invalid_envelope, other_session, other_sequence;
  uint32_t other_kind, oversized, accepted;
} spi_wire_diag_t;
static spi_wire_diag_t s_wire_diag;

static void record_wire_reply(const uint8_t *wire,
                              size_t size,
                              const spi_transport_header_t *reply,
                              bool is_valid,
                              size_t capacity) {
  uint32_t *counter;
  if (!is_valid) {
    bool is_zero = true, is_ones = true;
    for (size_t i = 0; i < size && (is_zero || is_ones); ++i) {
      is_zero = is_zero && wire[i] == 0;
      is_ones = is_ones && wire[i] == UINT8_MAX;
    }
    counter = is_zero   ? &s_wire_diag.raw_zero
              : is_ones ? &s_wire_diag.raw_ones
                        : &s_wire_diag.invalid_envelope;
  } else if (reply->kind != SPI_TRANSPORT_RESPONSE) {
    counter = &s_wire_diag.other_kind;
  } else if (reply->master_session != s_master_session || reply->slave_session != s_slave_session) {
    counter = &s_wire_diag.other_session;
  } else if (reply->sequence != s_transaction) {
    counter = &s_wire_diag.other_sequence;
  } else if (reply->frame_size > capacity) {
    counter = &s_wire_diag.oversized;
  } else {
    counter = &s_wire_diag.accepted;
  }
  if (*counter != UINT32_MAX)
    ++*counter;
}

static uint64_t new_session(void) {
  uint64_t session;
  do {
    esp_fill_random(&session, sizeof(session));
  } while (!session);
  return session;
}

static bool transport_recovery(const spi_transport_header_t *reply) {
  if (reply->kind != SPI_TRANSPORT_RECOVER || reply->frame_size != SPI_FRAME_SIZE ||
      (reply->master_session != s_master_session &&
       reply->master_session != SPI_TRANSPORT_RECOVERY_BROADCAST))
    return false;
  s_transport_ready = false;
  s_recovery_quiet_until = esp_timer_get_time() + SPI_TRANSPORT_RECOVERY_PAUSE_MS * 1000;
  return true;
}

static esp_err_t transport_sync(int64_t deadline) {
  while (esp_timer_get_time() < s_recovery_quiet_until) {
    if (deadline <= s_recovery_quiet_until)
      return ESP_ERR_TIMEOUT;
    vTaskDelay(pdMS_TO_TICKS(SPI_POLL_SLOW_MS));
  }
  if (!s_master_session || s_transaction == UINT32_MAX) {
    s_master_session = new_session();
    s_transaction = 0;
    s_transport_ready = false;
  }
  if (s_transport_ready)
    return ESP_OK;
  const uint32_t sequence = ++s_transaction;
  s_slave_session = 0;
  while (esp_timer_get_time() < deadline) {
    memset(s_wire_tx, 0, SPI_TRANSPORT_FRAME_SIZE);
    spi_transport_seal(
        s_wire_tx, SPI_FRAME_SIZE, SPI_TRANSPORT_HELLO, s_master_session, 0, sequence);
    esp_err_t ret = spi_bridge_phy_transmit(s_wire_tx, NULL, SPI_TRANSPORT_FRAME_SIZE);
    if (ret != ESP_OK)
      return ret;
    // Only HELLO is retried. It cannot dispatch an application command.
    vTaskDelay(pdMS_TO_TICKS(SPI_POLL_SLOW_MS));
    if (esp_timer_get_time() >= deadline)
      break;
    memset(s_wire_tx, 0, SPI_TRANSPORT_FRAME_SIZE);
    memset(s_wire_rx, 0, SPI_TRANSPORT_FRAME_SIZE);
    ret = spi_bridge_phy_transmit(s_wire_tx, s_wire_rx, SPI_TRANSPORT_FRAME_SIZE);
    if (ret != ESP_OK)
      return ret;
    spi_transport_header_t reply;
    if (spi_transport_valid(s_wire_rx, SPI_TRANSPORT_FRAME_SIZE, &reply) &&
        transport_recovery(&reply))
      return ESP_ERR_INVALID_STATE;
    if (spi_transport_valid(s_wire_rx, SPI_TRANSPORT_FRAME_SIZE, &reply) &&
        reply.frame_size == SPI_FRAME_SIZE && reply.slave_session &&
        spi_transport_matches(&reply, s_master_session, reply.slave_session, sequence)) {
      s_slave_session = reply.slave_session;
      s_transport_ready = true;
      return ESP_OK;
    }
    vTaskDelay(pdMS_TO_TICKS(SPI_POLL_SLOW_MS));
  }
  return ESP_ERR_TIMEOUT;
}

static esp_err_t transport_send_frame(const uint8_t *frame, size_t frame_size, int64_t deadline) {
  s_can_retry_request = false;
  if (s_peer_may_sleep) {
    // HELLO is retryable and wakes CS. No application command is sent until acknowledged.
    s_transport_ready = false;
    s_peer_may_sleep = false;
  }
  esp_err_t ret = transport_sync(deadline);
  if (ret != ESP_OK)
    return ret;
  if (esp_timer_get_time() >= deadline)
    return ESP_ERR_TIMEOUT;
  if (s_transaction == UINT32_MAX) {
    s_transport_ready = false;
    return ESP_ERR_INVALID_STATE;
  }
  ++s_transaction;
  memcpy(s_wire_tx + SPI_TRANSPORT_HEADER_SIZE, frame, frame_size);
  spi_transport_seal(s_wire_tx,
                     (uint16_t)frame_size,
                     SPI_TRANSPORT_REQUEST,
                     s_master_session,
                     s_slave_session,
                     s_transaction);
  const spi_header_t *header = (const spi_header_t *)frame;
  spi_id_t command = spi_header_cmd(header);
  s_can_retry_request =
      SPI_CMD_CAT(command) == SPI_CAT_ETHERNET || command == SPI_ID_HOST_TX ||
      command == SPI_ID_HOST_STATUS || command == SPI_ID_HOST_WEB_STATUS ||
      command == SPI_ID_HOST_WEB_TX || command == SPI_ID_HOST_WEB_RX ||
      command == SPI_ID_SYSTEM_STATUS || command == SPI_ID_SYSTEM_PING ||
      command == SPI_ID_SYSTEM_STREAM || command == SPI_ID_WIFI_SCAN_STATUS ||
      command == SPI_ID_WIFI_APP_EVIL_TWIN || command == SPI_ID_WIFI_EVIL_TWIN_TEMPLATE ||
      command == SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION_COUNT ||
      command == SPI_ID_WIFI_EVIL_TWIN_GET_SUBMISSION ||
      command == SPI_ID_WIFI_EVIL_TWIN_RESET_SUBMISSIONS ||
      command == SPI_ID_WIFI_GET_AP_CLIENT_COUNT || command == SPI_ID_WIFI_GET_AP_CLIENTS ||
      command == SPI_ID_WIFI_EVIL_TWIN_TMPL_BEGIN || command == SPI_ID_WIFI_EVIL_TWIN_TMPL_CHUNK ||
      command == SPI_ID_WIFI_EVIL_TWIN_TMPL_CLEAR || command == SPI_ID_BOARD_NEGOTIATE ||
      command == SPI_ID_BOARD_STATE || command == SPI_ID_BOARD_SET;
  s_cached_request_size = frame_size + SPI_TRANSPORT_HEADER_SIZE;
  if (s_can_retry_request)
    memcpy(s_cached_request, s_wire_tx, s_cached_request_size);
  if (spi_header_cmd(header) == SPI_ID_SYSTEM_POWER_STATE &&
      header->length == SPI_POWER_REQUEST_SIZE && frame[sizeof(*header)] != SPI_POWER_ACTIVE)
    s_peer_may_sleep = true;
  ret = spi_bridge_phy_transmit(s_wire_tx, NULL, frame_size + SPI_TRANSPORT_HEADER_SIZE);
  if (ret != ESP_OK)
    s_transport_ready = false;
  return ret;
}

static esp_err_t transport_send(const uint8_t *frame, int64_t deadline) {
  return transport_send_frame(frame, SPI_FRAME_SIZE, deadline);
}

static esp_err_t transport_read(uint8_t *out_frame, size_t frame_size) {
  const size_t wire_size = frame_size + SPI_TRANSPORT_HEADER_SIZE;
  memset(s_wire_tx, 0, wire_size);
  spi_transport_seal(s_wire_tx,
                     SPI_FRAME_SIZE,
                     SPI_TRANSPORT_FETCH,
                     s_master_session,
                     s_slave_session,
                     s_transaction);
  memset(s_wire_rx, 0, wire_size);
  memset(out_frame, 0, frame_size);
  esp_err_t ret = spi_bridge_phy_transmit(s_wire_tx, s_wire_rx, wire_size);
  if (ret != ESP_OK) {
    s_transport_ready = false;
    return ret;
  }
  spi_transport_header_t reply;
  bool is_valid = spi_transport_valid(s_wire_rx, wire_size, &reply);
  record_wire_reply(s_wire_rx, wire_size, &reply, is_valid, frame_size);
  if (is_valid && transport_recovery(&reply))
    return ESP_ERR_INVALID_STATE;
  if (is_valid && reply.frame_size <= frame_size &&
      spi_transport_matches(&reply, s_master_session, s_slave_session, s_transaction))
    memcpy(out_frame, s_wire_rx + SPI_TRANSPORT_HEADER_SIZE, reply.frame_size);
  return ESP_OK;
}

typedef struct {
  spi_id_t id;
  spi_stream_cb_t cb;
} stream_cb_slot_t;

static SemaphoreHandle_t s_spi_mutex = NULL;
static TaskHandle_t s_stream_task_handle = NULL;
// The stream task's stack lives in PSRAM (16 KB) and is allocated once, so its
// creation never competes for scarce internal RAM. The task is persistent: it
// idles instead of self-deleting, so it is created exactly once and reused.
static StackType_t *s_stream_stack = NULL;
static StaticTask_t *s_stream_tcb = NULL;
static volatile bool s_is_command_in_flight = false;
static atomic_bool s_bridge_alive = true;
static atomic_bool s_suspended = false;
#define SPI_RECOVERY_BOOT_GRACE_MS 10000
static atomic_uint s_maintenance_end_ms;
static atomic_bool s_recovery_disabled;
static atomic_int s_maintenance_count;
static _Atomic(TaskHandle_t) s_recovery_owner;
static atomic_uint s_link_generation;

static bool recovery_allows_traffic(void) {
  return atomic_load(&s_maintenance_count) >= 0 ||
         atomic_load(&s_recovery_owner) == xTaskGetCurrentTaskHandle();
}

static bool recovery_allows_command(spi_id_t id) {
  if (atomic_load(&s_maintenance_count) >= 0)
    return true;
  if (!recovery_allows_traffic())
    return false;
  return id == SPI_ID_SYSTEM_PING || id == SPI_ID_SYSTEM_VERSION ||
         id == SPI_ID_SYSTEM_PROTO_VERSION || id == SPI_ID_BOARD_NEGOTIATE ||
         id == SPI_ID_BOARD_STATE;
}

// Small diagnostic control records survive transport loss; no packet payloads are stored.
static spi_bridge_failure_t s_failures[SPI_BRIDGE_FAILURE_COUNT];
static portMUX_TYPE s_failure_lock = portMUX_INITIALIZER_UNLOCKED;

static atomic_uint s_stream_epoch;
static portMUX_TYPE s_stream_cb_lock = portMUX_INITIALIZER_UNLOCKED;
static stream_cb_slot_t s_stream_cbs[SPI_STREAM_CB_SLOTS] = {0};
static spi_bridge_mode_t s_bridge_mode = SPI_BRIDGE_MODE_IRQ;
// Accessed only while the bridge mutex is held. Diagnostics identify receive
// attempts, not credentials or wire replay sequences.
static uint32_t s_rx_serial = 0;
static uint32_t s_rx_success = 0;

typedef struct {
  uint32_t serial, polls, zero, ones, bad_sync, bad_type, bad_len, bad_crc, wrong_id, retries;
  int64_t started;
  // Only the first nonblank bad-sync command frame. Analyse after failure,
  // never during polling; these bytes are transient and are never logged.
  uint32_t sample_poll, sample_us;
  uint8_t sample[SPI_FRAME_SIZE];
} rx_diag_t;

typedef struct {
  unsigned headers, complete, crc_ok;
  int first_header_bit, first_crc_bit;
} rx_shape_t;

// Diagnostic only: look for a COMPLETE expected response already present at
// a later bit offset in a rejected frame. No bits are invented, no tail is
// padded, no response is accepted and no command is repeated. A negative
// result cannot distinguish truncation, lost leading bits and arbitrary noise.
static uint8_t sample_byte(const uint8_t *raw, size_t bit) {
  size_t at = bit / 8;
  unsigned shift = bit % 8;
  return shift ? (uint8_t)((raw[at] << shift) | (raw[at + 1] >> (8 - shift))) : raw[at];
}

static rx_shape_t classify_rx_shape(const uint8_t *raw, size_t bytes, uint16_t cmd) {
  rx_shape_t result = {.first_header_bit = -1, .first_crc_bit = -1};
  if (!raw || bytes < sizeof(spi_header_t) || bytes > SPI_FRAME_SIZE)
    return result;
  const size_t bits = bytes * 8;
  uint8_t candidate[SPI_FRAME_SIZE];
  for (size_t bit = 0; bit + sizeof(spi_header_t) * 8 <= bits; ++bit) {
    if (sample_byte(raw, bit) != SPI_SYNC_BYTE)
      continue;
    for (size_t i = 0; i < sizeof(spi_header_t); ++i)
      candidate[i] = sample_byte(raw, bit + i * 8);
    const spi_header_t *h = (const spi_header_t *)candidate;
    if (h->type != SPI_TYPE_RESP || spi_header_cmd(h) != cmd || h->length < SPI_RESP_STATUS_SIZE)
      continue;
    result.headers++;
    if (result.first_header_bit < 0)
      result.first_header_bit = (int)bit;
    size_t total = sizeof(spi_header_t) + h->length;
    if (bit + total * 8 > bits)
      continue;
    result.complete++;
    for (size_t i = sizeof(spi_header_t); i < total; ++i)
      candidate[i] = sample_byte(raw, bit + i * 8);
    if (!spi_frame_valid(h, h->length))
      continue;
    result.crc_ok++;
    if (result.first_crc_bit < 0)
      result.first_crc_bit = (int)bit;
  }
  return result;
}

static void log_rx_failure(const rx_diag_t *d, uint16_t cmd, esp_err_t error) {
  // One bounded summary per failed receive. Never print raw frames, payloads,
  // pairing material, SSIDs or audio; blank polls stay silent individually.
  ESP_LOGW(TAG,
           "rx_fail cmd=0x%04x serial=%lu ok=%lu hz=%lu err=0x%x ms=%lu "
           "polls=%lu zero=%lu ones=%lu sync=%lu type=%lu len=%lu crc=%lu other=%lu retries=%lu",
           (unsigned)cmd,
           (unsigned long)d->serial,
           (unsigned long)s_rx_success,
           (unsigned long)spi_bridge_phy_get_clock_hz(),
           (unsigned)error,
           (unsigned long)((esp_timer_get_time() - d->started) / 1000),
           (unsigned long)d->polls,
           (unsigned long)d->zero,
           (unsigned long)d->ones,
           (unsigned long)d->bad_sync,
           (unsigned long)d->bad_type,
           (unsigned long)d->bad_len,
           (unsigned long)d->bad_crc,
           (unsigned long)d->wrong_id,
           (unsigned long)d->retries);
  ESP_LOGW(TAG,
           "rx_wire cmd=0x%04x zero=%lu ones=%lu invalid=%lu session=%lu sequence=%lu "
           "kind=%lu oversized=%lu accepted=%lu",
           (unsigned)cmd,
           (unsigned long)s_wire_diag.raw_zero,
           (unsigned long)s_wire_diag.raw_ones,
           (unsigned long)s_wire_diag.invalid_envelope,
           (unsigned long)s_wire_diag.other_session,
           (unsigned long)s_wire_diag.other_sequence,
           (unsigned long)s_wire_diag.other_kind,
           (unsigned long)s_wire_diag.oversized,
           (unsigned long)s_wire_diag.accepted);
  if (d->sample_poll) {
    rx_shape_t shape = classify_rx_shape(d->sample, sizeof(d->sample), cmd);
    ESP_LOGW(TAG,
             "rx_shape cmd=0x%04x sample_poll=%lu sample_us=%lu "
             "headers=%u complete=%u crc_ok=%u first_header_bit=%d first_crc_bit=%d",
             (unsigned)cmd,
             (unsigned long)d->sample_poll,
             (unsigned long)d->sample_us,
             shape.headers,
             shape.complete,
             shape.crc_ok,
             shape.first_header_bit,
             shape.first_crc_bit);
  }
}

static void stream_task(void *arg);
static esp_err_t fetch_stream(const uint8_t **out_records, uint16_t *out_batch_len);
static esp_err_t recv_frame(uint8_t *tx_buf,
                            uint8_t *rx_buf,
                            size_t frame_size,
                            uint16_t expect_cmd,
                            bool match_cmd,
                            int64_t deadline);
static esp_err_t
retain_failure(spi_id_t command, spi_bridge_phase_t phase, int64_t started, esp_err_t error);
static spi_stream_cb_t get_stream_cb(spi_id_t id);
static bool has_any_stream_cb(void);

static esp_err_t status_to_err(spi_status_t status) {
  switch (status) {
    case SPI_STATUS_OK:
      return ESP_OK;
    case SPI_STATUS_BUSY:
      return ESP_ERR_INVALID_STATE;
    case SPI_STATUS_UNSUPPORTED:
      return ESP_ERR_NOT_SUPPORTED;
    case SPI_STATUS_INVALID_ARG:
      return ESP_ERR_INVALID_ARG;
    case SPI_STATUS_NOT_FOUND:
      return ESP_ERR_NOT_FOUND;
    case SPI_STATUS_ERROR:
    default:
      return ESP_FAIL;
  }
}

// Public functions

esp_err_t spi_bridge_master_init(void) {
  return spi_bridge_master_init_mode(SPI_BRIDGE_MODE_IRQ);
}

esp_err_t spi_bridge_master_init_mode(spi_bridge_mode_t mode) {
  s_bridge_mode = mode;
  s_transport_ready = false;
  if (s_spi_mutex == NULL) {
    s_spi_mutex = xSemaphoreCreateMutex();
  }
  return spi_bridge_phy_init_ex(mode == SPI_BRIDGE_MODE_IRQ);
}

esp_err_t spi_bridge_set_clock_hz(uint32_t hz) {
  if (hz != 2000000u && hz != 4000000u && hz != 10000000u)
    return ESP_ERR_INVALID_ARG;
  if (!recovery_allows_traffic() || s_suspended || s_spi_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  // Recheck after waiting: a legacy owner could have suspended the bridge
  // while this caller was waiting for the last transaction to finish.
  if (!recovery_allows_traffic() || s_suspended) {
    xSemaphoreGive(s_spi_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  esp_err_t ret = spi_bridge_phy_set_clock_hz(hz);
  if (ret != ESP_OK && spi_bridge_phy_get_clock_hz() == 0)
    s_bridge_alive = false;
  xSemaphoreGive(s_spi_mutex);
  return ret;
}

uint32_t spi_bridge_get_clock_hz(void) {
  if (s_spi_mutex == NULL || xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    return 0;
  uint32_t hz = spi_bridge_phy_get_clock_hz();
  xSemaphoreGive(s_spi_mutex);
  return hz;
}

// Read one response/stream frame from the slave into rx_buf.
//   IRQ mode:  wait for the C5's IRQ pulse, then clock a single frame.
//   POLL mode: re-clock the bus until a frame with a valid sync byte (and, when
//              match_cmd, the expected category/op) comes back. While the slave
//              is still busy it has no TX armed and reads back as junk, so we
//              retry until it answers or the timeout elapses.
#include "muse_response_realign.inc"

// tx_buf is used as the (zeroed) outgoing dummy; frame_size is the transfer size.
static esp_err_t recv_frame(uint8_t *tx_buf,
                            uint8_t *rx_buf,
                            size_t frame_size,
                            uint16_t expect_cmd,
                            bool match_cmd,
                            int64_t deadline) {
  rx_diag_t diag = {.serial = ++s_rx_serial, .started = esp_timer_get_time()};
  memset(&s_wire_diag, 0, sizeof(s_wire_diag));
  memset(tx_buf, 0, frame_size);

  if (s_bridge_mode == SPI_BRIDGE_MODE_IRQ) {
    int64_t remaining = deadline - esp_timer_get_time();
    if (remaining <= 0)
      return ESP_ERR_TIMEOUT;
    esp_err_t ret = spi_bridge_phy_wait_irq((uint32_t)(remaining / 1000));
    if (ret != ESP_OK) {
      log_rx_failure(&diag, expect_cmd, ret);
      return ret;
    }
    memset(rx_buf, 0, frame_size);
    diag.polls++;
    ret = transport_read(rx_buf, frame_size);
    if (ret != ESP_OK)
      log_rx_failure(&diag, expect_cmd, ret);
    else
      s_rx_success++;
    return ret;
  }

  // POLL mode.
  esp_rom_delay_us(SPI_POLL_PREWAIT_US); // let the slave arm its response first
  uint32_t tries = 0;
  int64_t next_cached_retry = diag.started + SPI_CACHED_REQUEST_RETRY_US;
  while (esp_timer_get_time() < deadline) {
    memset(rx_buf, 0, frame_size);
    diag.polls++;
    esp_err_t ret = transport_read(rx_buf, frame_size);
    if (ret != ESP_OK) {
      log_rx_failure(&diag, expect_cmd, ret);
      return ret;
    }
    const spi_header_t *resp = (const spi_header_t *)rx_buf;
    bool armed = false;
    if (resp->sync != SPI_SYNC_BYTE) {
      bool zero = rx_buf[0] == 0, ones = rx_buf[0] == 0xff;
      for (size_t i = 1; i < frame_size && (zero || ones); ++i) {
        zero = zero && rx_buf[i] == 0;
        ones = ones && rx_buf[i] == 0xff;
      }
      if (zero)
        diag.zero++;
      else if (ones)
        diag.ones++;
      else {
        diag.bad_sync++;
        if (!diag.sample_poll && match_cmd && frame_size == SPI_FRAME_SIZE) {
          memcpy(diag.sample, rx_buf, SPI_FRAME_SIZE);
          diag.sample_poll = diag.polls;
          diag.sample_us = (uint32_t)(esp_timer_get_time() - diag.started);
        }
      }
    } else if (resp->type != SPI_TYPE_RESP && resp->type != SPI_TYPE_STREAM) {
      diag.bad_type++;
    } else {
      // sync + type is only 16 bits of recognition, so junk on the bus (while the
      // slave has no TX armed) can clear it by chance and stop the poll on a false
      // frame. Confirm with the CRC before accepting: a frame that fails it is not
      // a real response, so keep re-clocking for one. data_len is the CRC-covered
      // span - header.length for RESP, or the leading u16 batch_len plus its own 2
      // bytes for STREAM - bounded to the buffer so a junk length cannot make the
      // recompute read past rx_buf.
      uint32_t data_len;
      if (resp->type == SPI_TYPE_STREAM) {
        uint16_t batch_len = (uint16_t)rx_buf[sizeof(spi_header_t)] |
                             ((uint16_t)rx_buf[sizeof(spi_header_t) + 1] << 8);
        data_len = (uint32_t)sizeof(uint16_t) + batch_len;
      } else {
        data_len = resp->length;
      }
      if (data_len > (uint32_t)(frame_size - sizeof(spi_header_t))) {
        diag.bad_len++;
      } else if (!spi_frame_valid(resp, (uint16_t)data_len)) {
        diag.bad_crc++;
      } else {
        armed = true;
      }
    }
    if (armed && (!match_cmd || spi_header_cmd(resp) == expect_cmd)) {
      s_rx_success++;
      return ESP_OK;
    }
    if (!armed && match_cmd && muse_response_realign(rx_buf, frame_size, expect_cmd)) {
      s_rx_success++;
      return ESP_OK;
    }
    if (armed)
      diag.wrong_id++;
    if (frame_size > SPI_FRAME_SIZE && esp_timer_get_time() < deadline) {
      // C5 rearms a command-sized RX after TX. A long stream poll cannot
      // request its cache; send a short FETCH before the next long read.
      uint8_t fetch_reply[SPI_FRAME_SIZE];
      ret = transport_read(fetch_reply, sizeof(fetch_reply));
      if (ret != ESP_OK) {
        log_rx_failure(&diag, expect_cmd, ret);
        return ret;
      }
    }
    int64_t now = esp_timer_get_time();
    if (match_cmd && s_can_retry_request && now >= next_cached_retry && now < deadline) {
      // The locked session/sequence stays identical: C5 returns its cache without redispatch.
      ret = spi_bridge_phy_transmit(s_cached_request, NULL, s_cached_request_size);
      if (ret != ESP_OK) {
        s_transport_ready = false;
        log_rx_failure(&diag, expect_cmd, ret);
        return ret;
      }
      ++diag.retries;
      next_cached_retry = now + SPI_CACHED_REQUEST_RETRY_US;
    }
    if (tries++ < SPI_POLL_FAST_TRIES) {
      esp_rom_delay_us(SPI_POLL_FAST_US);
    } else {
      vTaskDelay(pdMS_TO_TICKS(SPI_POLL_SLOW_MS));
    }
  }

  s_transport_ready = false;
  log_rx_failure(&diag, expect_cmd, ESP_ERR_TIMEOUT);
  return ESP_ERR_TIMEOUT;
}

void spi_bridge_register_stream_cb(spi_id_t id, spi_stream_cb_t cb) {
  if (cb == NULL) {
    spi_bridge_unregister_stream_cb(id);
    return;
  }

  int free_slot = -1;
  portENTER_CRITICAL(&s_stream_cb_lock);
  for (int i = 0; i < SPI_STREAM_CB_SLOTS; i++) {
    if (s_stream_cbs[i].cb != NULL && s_stream_cbs[i].id == id) {
      s_stream_cbs[i].cb = cb;
      portEXIT_CRITICAL(&s_stream_cb_lock);
      return;
    }
    if (s_stream_cbs[i].cb == NULL && free_slot < 0) {
      free_slot = i;
    }
  }
  if (free_slot < 0) {
    portEXIT_CRITICAL(&s_stream_cb_lock);
    ESP_LOGE(TAG, "No free stream cb slot for id 0x%04X", id);
    led_signal_error();
    return;
  }
  s_stream_cbs[free_slot].id = id;
  s_stream_cbs[free_slot].cb = cb;
  portEXIT_CRITICAL(&s_stream_cb_lock);

  if (s_stream_task_handle == NULL) {
    if (s_spi_mutex == NULL) {
      s_spi_mutex = xSemaphoreCreateMutex();
    }
    if (s_stream_stack == NULL)
      s_stream_stack =
          heap_caps_malloc(SPI_STREAM_TASK_STACK * sizeof(StackType_t), MALLOC_CAP_SPIRAM);
    // The stack may live in PSRAM, but the TCB must be in internal RAM (the
    // scheduler touches it with the cache off) - it is only a few hundred bytes.
    if (s_stream_tcb == NULL)
      s_stream_tcb = heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (s_stream_stack == NULL || s_stream_tcb == NULL) {
      ESP_LOGE(TAG, "Failed to allocate SPI stream task PSRAM stack");
      led_signal_error();
      return;
    }
    s_stream_task_handle = xTaskCreateStaticPinnedToCore(stream_task,
                                                         "spi_stream",
                                                         SPI_STREAM_TASK_STACK,
                                                         NULL,
                                                         SYS_PRIO_SERVICE_HI,
                                                         s_stream_stack,
                                                         s_stream_tcb,
                                                         SYS_CORE_RADIO);
    if (s_stream_task_handle == NULL) {
      ESP_LOGE(TAG, "Failed to create SPI stream task");
      led_signal_error();
    }
  }
}

void spi_bridge_unregister_stream_cb(spi_id_t id) {
  portENTER_CRITICAL(&s_stream_cb_lock);
  for (int i = 0; i < SPI_STREAM_CB_SLOTS; i++) {
    if (s_stream_cbs[i].cb != NULL && s_stream_cbs[i].id == id) {
      s_stream_cbs[i].cb = NULL;
      s_stream_cbs[i].id = 0;
      break;
    }
  }
  portEXIT_CRITICAL(&s_stream_cb_lock);
}

esp_err_t spi_bridge_stream_barrier(uint32_t timeout_ms) {
  if (s_stream_task_handle == NULL)
    return ESP_OK;
  if (xTaskGetCurrentTaskHandle() == s_stream_task_handle)
    return ESP_ERR_INVALID_STATE;
  unsigned epoch = atomic_load(&s_stream_epoch);
  TickType_t started = xTaskGetTickCount();
  while (atomic_load(&s_stream_epoch) == epoch) {
    if (xTaskGetTickCount() - started >= pdMS_TO_TICKS(timeout_ms))
      return ESP_ERR_TIMEOUT;
    vTaskDelay(1);
  }
  return ESP_OK;
}

void spi_bridge_set_alive(bool alive) {
  s_bridge_alive = alive;
}

bool spi_bridge_is_alive(void) {
  return s_bridge_alive;
}

void spi_bridge_recovery_disable(void) {
  atomic_store(&s_recovery_disabled, true);
}
bool spi_bridge_recovery_is_disabled(void) {
  return atomic_load(&s_recovery_disabled);
}

bool spi_bridge_idle_request_permitted(void) {
  return s_bridge_alive && !s_suspended && atomic_load(&s_maintenance_count) == 0;
}

bool spi_bridge_recovery_permitted(void) {
  uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
  return !s_suspended && !spi_bridge_recovery_is_disabled() &&
         atomic_load(&s_maintenance_count) == 0 &&
         now - atomic_load(&s_maintenance_end_ms) >= SPI_RECOVERY_BOOT_GRACE_MS;
}

esp_err_t spi_bridge_maintenance_begin(void) {
  int count = atomic_load(&s_maintenance_count);
  while (count >= 0) {
    if (atomic_compare_exchange_weak(&s_maintenance_count, &count, count + 1))
      return ESP_OK;
  }
  return ESP_ERR_INVALID_STATE;
}

void spi_bridge_maintenance_end(void) {
  atomic_store(&s_maintenance_end_ms, (uint32_t)(esp_timer_get_time() / 1000));
  int count = atomic_load(&s_maintenance_count);
  while (count > 0 && !atomic_compare_exchange_weak(&s_maintenance_count, &count, count - 1)) {}
}

uint32_t spi_bridge_link_generation(void) {
  return atomic_load(&s_link_generation);
}

esp_err_t spi_bridge_recovery_begin(uint32_t timeout_ms) {
  if (!spi_bridge_recovery_permitted())
    return ESP_ERR_INVALID_STATE;
  int expected = 0;
  if (!atomic_compare_exchange_strong(&s_maintenance_count, &expected, -1))
    return ESP_ERR_INVALID_STATE;
  atomic_store(&s_recovery_owner, xTaskGetCurrentTaskHandle());
  esp_err_t ret = spi_bridge_lock(timeout_ms);
  if (ret == ESP_OK) {
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (s_suspended || spi_bridge_recovery_is_disabled() ||
        now_ms - atomic_load(&s_maintenance_end_ms) < SPI_RECOVERY_BOOT_GRACE_MS ||
        !spi_bridge_phy_is_idle())
      ret = ESP_ERR_INVALID_STATE;
    else {
      s_bridge_alive = false;
      s_transport_ready = false;
      s_master_session = 0;
      s_slave_session = 0;
      s_transaction = 0;
      s_recovery_quiet_until = 0;
      atomic_fetch_add(&s_link_generation, 1);
    }
    spi_bridge_unlock();
    if (ret == ESP_OK)
      ret = spi_bridge_stream_barrier(timeout_ms);
  }
  if (ret != ESP_OK) {
    atomic_store(&s_recovery_owner, NULL);
    atomic_store(&s_maintenance_count, 0);
  }
  return ret;
}

void spi_bridge_recovery_finish(bool alive) {
  if (atomic_load(&s_recovery_owner) != xTaskGetCurrentTaskHandle())
    return;
  s_bridge_alive = alive;
  atomic_store(&s_recovery_owner, NULL);
  atomic_store(&s_maintenance_count, 0);
}

void spi_bridge_suspend(bool suspended) {
  s_suspended = suspended;
  if (suspended && s_spi_mutex != NULL) {
    // Set the flag first (above) so no new command starts, then wait for any
    // in-flight transaction to finish before the caller swaps the PHY device.
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
      xSemaphoreGive(s_spi_mutex);
    }
  }
}

uint32_t spi_bridge_get_timeout(spi_id_t id) {
  if (id >= SPI_ID_WIFI_SCAN && id <= SPI_ID_WIFI_APP_PROBE_MON) {
    return SPI_TIMEOUT_WIFI_MS;
  }
  switch (id) {
    case SPI_ID_BT_INIT:
    case SPI_ID_BT_START:
    case SPI_ID_BT_STOP:
    case SPI_ID_BT_DEINIT:
    case SPI_ID_BT_SCAN:
    case SPI_ID_BT_HID_INIT:
    case SPI_ID_BT_HID_DEINIT:
    case SPI_ID_BT_APP_SCANNER:
    case SPI_ID_BT_APP_SNIFFER:
    case SPI_ID_BT_APP_SPAM:
    case SPI_ID_BT_APP_FLOOD:
    case SPI_ID_BT_APP_SKIMMER:
    case SPI_ID_BT_APP_TRACKER:
    case SPI_ID_BT_APP_GATT_EXP:
    case SPI_ID_MESH_BLE_INIT:
    case SPI_ID_MESH_BLE_STOP:
    case SPI_ID_MCORE_BLE_INIT:
    case SPI_ID_MCORE_BLE_STOP:
    case SPI_ID_HOST_BLE_INIT:
    case SPI_ID_HOST_BLE_STOP:
      return SPI_TIMEOUT_BLE_LIFECYCLE_MS;
    default:
      return SPI_TIMEOUT_DEFAULT_MS;
  }
}

#define SCAN_STATUS_POLL_MS 250
// ~40 s ceiling (matches SPI_TIMEOUT_WIFI_MS). This is only the upper bound: the
// loop returns as soon as the scan reports done, so a fast scan is not delayed.
#define SCAN_STATUS_MAX_POLLS 160

esp_err_t
spi_bridge_run_scan(spi_id_t scan_id, spi_id_t status_id, const uint8_t *payload, uint8_t len) {
  // Fire the async scan (the C5 returns immediately) then poll the status until
  // it clears. The bridge is free between polls, so the UI and other peripherals
  // are not blocked for the whole scan.
  esp_err_t err = spi_bridge_send_command(
      scan_id, payload, len, NULL, NULL, 0, spi_bridge_get_timeout(scan_id));
  if (err != ESP_OK) {
    return err;
  }
  for (int i = 0; i < SCAN_STATUS_MAX_POLLS; i++) {
    vTaskDelay(pdMS_TO_TICKS(SCAN_STATUS_POLL_MS));
    spi_header_t resp;
    uint8_t busy = 1;
    if (spi_bridge_send_command(
            status_id, NULL, 0, &resp, &busy, sizeof(busy), spi_bridge_get_timeout(status_id)) ==
            ESP_OK &&
        busy == 0) {
      return ESP_OK;
    }
  }
  return ESP_ERR_TIMEOUT;
}

esp_err_t spi_bridge_get_failures(spi_bridge_failure_t *out_failures, bool is_clear) {
  if (out_failures == NULL)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_failure_lock);
  memcpy(out_failures, s_failures, sizeof(s_failures));
  if (is_clear)
    memset(s_failures, 0, sizeof(s_failures));
  portEXIT_CRITICAL(&s_failure_lock);
  return ESP_OK;
}

static esp_err_t send_command(spi_id_t id,
                              const uint8_t *payload,
                              uint8_t len,
                              spi_header_t *out_header,
                              uint8_t *out_payload,
                              size_t out_capacity,
                              uint32_t timeout_ms,
                              bool is_locked,
                              spi_bridge_phase_t *out_phase) {
  const int64_t started = esp_timer_get_time();
  const int64_t deadline = started + (int64_t)timeout_ms * 1000;
  spi_bridge_phase_t phase = SPI_BRIDGE_PHASE_LOCAL;
  if (out_phase != NULL)
    *out_phase = phase;
  if ((!payload && len) || !timeout_ms)
    return retain_failure(id, phase, started, ESP_ERR_INVALID_ARG);
  if (s_suspended || !recovery_allows_command(id) ||
      (!s_bridge_alive && id != SPI_ID_SYSTEM_PING &&
       atomic_load(&s_recovery_owner) != xTaskGetCurrentTaskHandle())) {
    if (id == SPI_ID_WIFI_APP_SNIFFER)
      ESP_LOGW(TAG,
               "Sniffer START blocked locally: suspended=%d alive=%d recovery_allows=%d",
               s_suspended,
               atomic_load(&s_bridge_alive),
               recovery_allows_command(id));
    return retain_failure(id, phase, started, ESP_ERR_INVALID_STATE);
  }
  if (s_spi_mutex == NULL) {
    s_spi_mutex = xSemaphoreCreateMutex();
  }
  if (!s_spi_mutex)
    return retain_failure(id, phase, started, ESP_ERR_NO_MEM);
  phase = SPI_BRIDGE_PHASE_LOCK;
  if (out_phase != NULL)
    *out_phase = phase;
  int64_t remaining = deadline - esp_timer_get_time();
  if (remaining <= 0 ||
      (!is_locked &&
       xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS((uint32_t)(remaining / 1000))) != pdTRUE)) {
    return retain_failure(id, phase, started, ESP_ERR_TIMEOUT);
  }
  phase = SPI_BRIDGE_PHASE_LOCAL;
  if (out_phase != NULL)
    *out_phase = phase;
  if (s_suspended || !recovery_allows_command(id) ||
      (!s_bridge_alive && id != SPI_ID_SYSTEM_PING &&
       atomic_load(&s_recovery_owner) != xTaskGetCurrentTaskHandle())) {
    if (id == SPI_ID_WIFI_APP_SNIFFER)
      ESP_LOGW(TAG,
               "Sniffer START blocked after lock: suspended=%d alive=%d recovery_allows=%d",
               s_suspended,
               atomic_load(&s_bridge_alive),
               recovery_allows_command(id));
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ESP_ERR_INVALID_STATE);
  }
  phase = SPI_BRIDGE_PHASE_SEND;
  if (out_phase != NULL)
    *out_phase = phase;
  s_is_command_in_flight = true;

  spi_header_t header = {.sync = SPI_SYNC_BYTE,
                         .type = SPI_TYPE_CMD,
                         .category = SPI_CMD_CAT(id),
                         .op = SPI_CMD_OP(id),
                         .length = len};

  uint8_t tx_buf[SPI_FRAME_SIZE];
  uint8_t rx_buf[SPI_FRAME_SIZE];
  memset(tx_buf, 0, sizeof(tx_buf));
  memcpy(tx_buf, &header, sizeof(header));
  if (payload != NULL && len > 0) {
    memcpy(tx_buf + sizeof(header), payload, len);
  }
  spi_frame_seal((spi_header_t *)tx_buf, len);

  esp_err_t ret = transport_send(tx_buf, deadline);
  if (ret != ESP_OK) {
    if (id == SPI_ID_WIFI_APP_SNIFFER)
      ESP_LOGW(TAG,
               "Sniffer START transport send failed: %s (ready=%d)",
               esp_err_to_name(ret),
               s_transport_ready);
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ret);
  }

  phase = SPI_BRIDGE_PHASE_RECEIVE;
  if (out_phase != NULL)
    *out_phase = phase;
  ret = recv_frame(tx_buf, rx_buf, SPI_FRAME_SIZE, id, true, deadline);
  if (ret != ESP_OK) {
    s_transport_ready = false;
    ESP_LOGW(TAG, "Command 0x%04X response failed; result may be unknown", id);
    led_signal_warning();
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ret);
  }

  phase = SPI_BRIDGE_PHASE_VALIDATE;
  if (out_phase != NULL)
    *out_phase = phase;
  spi_header_t *resp = (spi_header_t *)rx_buf;

  if (resp->sync != SPI_SYNC_BYTE) {
    ESP_LOGE(TAG, "Sync error: 0x%02X", resp->sync);
    led_signal_error();
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ESP_ERR_INVALID_RESPONSE);
  }

  // Integrity: reject a bus-corrupted frame instead of trusting its fields. The
  // stored length is bounded (uint8_t), so the CRC recompute stays inside rx_buf
  // even if length itself was flipped. Checked before the ID compare so a
  // corrupted op/category is caught here as corruption, not as a stale response.
  if (!spi_frame_valid(resp, resp->length)) {
    ESP_LOGW(TAG, "CRC mismatch on response to 0x%04X, dropping", id);
    led_signal_warning();
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ESP_ERR_INVALID_CRC);
  }

  if (resp->type != SPI_TYPE_RESP) {
    ESP_LOGE(TAG, "Invalid response type: 0x%02X", resp->type);
    led_signal_error();
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ESP_ERR_INVALID_RESPONSE);
  }

  if (spi_header_cmd(resp) != id) {
    // A previous command timed out (e.g. a long scan) and its response arrived
    // late, landing on this read. Reject it rather than handing the caller the
    // wrong data; the slave has already re-armed its RX, so the next command
    // resyncs on its own.
    ESP_LOGW(
        TAG, "Response ID mismatch (req 0x%04X, resp 0x%04X), dropping", id, spi_header_cmd(resp));
    led_signal_warning();
    s_is_command_in_flight = false;
    if (!is_locked)
      xSemaphoreGive(s_spi_mutex);
    return retain_failure(id, phase, started, ESP_ERR_INVALID_RESPONSE);
  }

  spi_status_t status = SPI_STATUS_ERROR;
  uint8_t data_len = 0;
  if (resp->length >= SPI_RESP_STATUS_SIZE) {
    status = (spi_status_t)rx_buf[sizeof(spi_header_t)];
    data_len = (uint8_t)(resp->length - SPI_RESP_STATUS_SIZE);
  }

  // Never write past the caller's buffer: clamp the copy (and the length we
  // report) to out_capacity. A slave that announces more bytes than expected -
  // by bug or by a corrupted length - then truncates here instead of overflowing.
  if (out_payload != NULL && data_len > out_capacity) {
    data_len = (uint8_t)out_capacity;
  }

  if (out_header != NULL) {
    *out_header = *resp;
    out_header->length = data_len;
  }

  if (data_len > 0 && out_payload != NULL) {
    memcpy(out_payload, rx_buf + sizeof(spi_header_t) + SPI_RESP_STATUS_SIZE, data_len);
  }

  if (id == SPI_ID_SYSTEM_POWER_STATE && resp->length >= SPI_RESP_STATUS_SIZE &&
      status != SPI_STATUS_OK)
    s_peer_may_sleep = false;
  phase = SPI_BRIDGE_PHASE_PEER;
  if (out_phase != NULL)
    *out_phase = phase;
  esp_err_t out = status_to_err(status);
  s_is_command_in_flight = false;
  if (!is_locked)
    xSemaphoreGive(s_spi_mutex);
  return retain_failure(id, phase, started, out);
}

esp_err_t spi_bridge_send_command(spi_id_t id,
                                  const uint8_t *payload,
                                  uint8_t len,
                                  spi_header_t *out_header,
                                  uint8_t *out_payload,
                                  size_t out_capacity,
                                  uint32_t timeout_ms) {
  return send_command(
      id, payload, len, out_header, out_payload, out_capacity, timeout_ms, false, NULL);
}

esp_err_t spi_bridge_send_command_with_phase(spi_id_t id,
                                             const uint8_t *payload,
                                             uint8_t len,
                                             spi_header_t *out_header,
                                             uint8_t *out_payload,
                                             size_t out_capacity,
                                             uint32_t timeout_ms,
                                             spi_bridge_phase_t *out_phase) {
  return send_command(
      id, payload, len, out_header, out_payload, out_capacity, timeout_ms, false, out_phase);
}

esp_err_t spi_bridge_request_deep_sleep_locked(uint32_t timeout_ms) {
  const uint8_t request[SPI_POWER_REQUEST_SIZE] = {SPI_POWER_DEEP, SPI_POWER_REVISION};
  if (s_spi_mutex == NULL)
    return ESP_ERR_INVALID_STATE;
  return send_command(
      SPI_ID_SYSTEM_POWER_STATE, request, sizeof(request), NULL, NULL, 0, timeout_ms, true, NULL);
}

static esp_err_t decode_ethernet_reply(const uint8_t *frame,
                                       spi_bridge_ethernet_exchange_t *exchange) {
  const spi_header_t *header = (const spi_header_t *)frame;
  if (header->sync != SPI_SYNC_BYTE || spi_header_cmd(header) != SPI_ID_ETHERNET_EXCHANGE)
    return ESP_ERR_INVALID_RESPONSE;
  if (header->type == SPI_TYPE_RESP) {
    if (header->length != SPI_RESP_STATUS_SIZE || !spi_frame_valid(header, header->length))
      return ESP_ERR_INVALID_RESPONSE;
    spi_status_t status = (spi_status_t)frame[sizeof(*header)];
    if (status == SPI_STATUS_BUSY)
      return ESP_ERR_NOT_FINISHED;
    return status == SPI_STATUS_OK ? ESP_ERR_INVALID_RESPONSE : status_to_err(status);
  }
  if (header->type != SPI_TYPE_STREAM || header->length != 0)
    return ESP_ERR_INVALID_RESPONSE;
  uint16_t length;
  memcpy(&length, frame + sizeof(*header), sizeof(length));
  if (length < SPI_ETHERNET_REPLY_META_SIZE ||
      length > SPI_ETHERNET_REPLY_META_SIZE + SPI_ETHERNET_MTU ||
      !spi_frame_valid(header, sizeof(length) + length))
    return ESP_ERR_INVALID_RESPONSE;
  const uint8_t *body = frame + sizeof(*header) + sizeof(length);
  uint32_t token;
  memcpy(&token, body, sizeof(token));
  uint8_t status = body[sizeof(token)];
  size_t bytes = length - SPI_ETHERNET_REPLY_META_SIZE;
  if (token != exchange->token || (status != SPI_STATUS_OK && status != SPI_STATUS_BUSY) ||
      (bytes != 0 && bytes < SPI_ETHERNET_HEADER_SIZE) || bytes > exchange->rx_capacity)
    return ESP_ERR_INVALID_RESPONSE;
  if (bytes != 0)
    memcpy(exchange->rx_data, body + SPI_ETHERNET_REPLY_META_SIZE, bytes);
  exchange->rx_length = bytes;
  exchange->tx_accepted = status == SPI_STATUS_OK;
  return ESP_OK;
}

esp_err_t spi_bridge_ethernet_exchange(spi_bridge_ethernet_exchange_t *exchange,
                                       uint32_t timeout_ms) {
  const spi_id_t id = SPI_ID_ETHERNET_EXCHANGE;
  const int64_t started = esp_timer_get_time();
  const int64_t deadline = started + (int64_t)timeout_ms * 1000;
  spi_bridge_phase_t phase = SPI_BRIDGE_PHASE_LOCAL;
  if (exchange == NULL)
    return retain_failure(id, phase, started, ESP_ERR_INVALID_ARG);
  exchange->rx_length = 0;
  exchange->tx_accepted = false;
  if (timeout_ms == 0 || exchange->token == 0 || exchange->rx_data == NULL ||
      exchange->tx_length > SPI_ETHERNET_MTU ||
      (exchange->tx_length != 0 &&
       (exchange->tx_data == NULL || exchange->tx_length < SPI_ETHERNET_HEADER_SIZE)))
    return retain_failure(id, phase, started, ESP_ERR_INVALID_ARG);
  if (s_suspended || !recovery_allows_command(id) || !s_bridge_alive)
    return retain_failure(id, phase, started, ESP_ERR_INVALID_STATE);
  phase = SPI_BRIDGE_PHASE_LOCK;
  int64_t remaining = deadline - esp_timer_get_time();
  esp_err_t ret = remaining > 0 ? spi_bridge_lock((uint32_t)(remaining / 1000)) : ESP_ERR_TIMEOUT;
  if (ret != ESP_OK)
    return retain_failure(id, phase, started, ret);
  phase = SPI_BRIDGE_PHASE_LOCAL;
  if (s_suspended || !recovery_allows_command(id) || !s_bridge_alive) {
    ret = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  // Serialized by the bridge mutex; bulk buffers never consume the caller's internal stack.
  static EXT_RAM_BSS_ATTR uint8_t s_packet_tx[SPI_STREAM_FRAME_SIZE];
  static EXT_RAM_BSS_ATTR uint8_t s_packet_rx[SPI_STREAM_FRAME_SIZE];
  memset(s_packet_tx, 0, sizeof(s_packet_tx));
  spi_header_t header = {.sync = SPI_SYNC_BYTE,
                         .type = SPI_TYPE_CMD,
                         .category = SPI_CMD_CAT(id),
                         .op = SPI_CMD_OP(id)};
  uint16_t length = SPI_ETHERNET_REQUEST_META_SIZE + exchange->tx_length;
  memcpy(s_packet_tx, &header, sizeof(header));
  memcpy(s_packet_tx + sizeof(header), &length, sizeof(length));
  uint8_t *body = s_packet_tx + sizeof(header) + sizeof(length);
  memcpy(body, &exchange->token, sizeof(exchange->token));
  if (exchange->tx_length != 0)
    memcpy(body + SPI_ETHERNET_REQUEST_META_SIZE, exchange->tx_data, exchange->tx_length);
  spi_frame_seal((spi_header_t *)s_packet_tx, sizeof(length) + length);
  s_is_command_in_flight = true;
  phase = SPI_BRIDGE_PHASE_SEND;
  ret = transport_send_frame(s_packet_tx, sizeof(s_packet_tx), deadline);
  if (ret != ESP_OK)
    goto cleanup;
  phase = SPI_BRIDGE_PHASE_RECEIVE;
  ret = recv_frame(s_packet_tx, s_packet_rx, sizeof(s_packet_rx), id, true, deadline);
  if (ret != ESP_OK) {
    s_transport_ready = false;
    goto cleanup;
  }
  phase = SPI_BRIDGE_PHASE_VALIDATE;
  ret = decode_ethernet_reply(s_packet_rx, exchange);
cleanup:
  s_is_command_in_flight = false;
  xSemaphoreGive(s_spi_mutex);
  // Explicit peer congestion is packet loss, not a link failure.
  return ret == ESP_ERR_NOT_FINISHED ? ret : retain_failure(id, phase, started, ret);
}

esp_err_t spi_bridge_lock(uint32_t timeout_ms) {
  if (s_spi_mutex == NULL)
    s_spi_mutex = xSemaphoreCreateMutex();
  if (s_spi_mutex == NULL)
    return ESP_ERR_NO_MEM;
  return (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) ? ESP_OK
                                                                            : ESP_ERR_TIMEOUT;
}

void spi_bridge_unlock(void) {
  if (s_spi_mutex != NULL)
    xSemaphoreGive(s_spi_mutex);
}

// Static functions

static spi_stream_cb_t get_stream_cb(spi_id_t id) {
  spi_stream_cb_t callback = NULL;
  portENTER_CRITICAL(&s_stream_cb_lock);
  for (int i = 0; i < SPI_STREAM_CB_SLOTS; i++) {
    if (s_stream_cbs[i].cb != NULL && s_stream_cbs[i].id == id) {
      callback = s_stream_cbs[i].cb;
      break;
    }
  }
  portEXIT_CRITICAL(&s_stream_cb_lock);
  return callback;
}

static bool has_any_stream_cb(void) {
  bool has_callback = false;
  portENTER_CRITICAL(&s_stream_cb_lock);
  for (int i = 0; i < SPI_STREAM_CB_SLOTS; i++) {
    if (s_stream_cbs[i].cb != NULL) {
      has_callback = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_stream_cb_lock);
  return has_callback;
}

// Fetches one batched stream frame. On ESP_OK, *out_records points into a
// static buffer holding the records region ([u16 op][u8 len][data]...) and
// *out_batch_len is its length in bytes (0 = no data pending). The returned
// pointer is valid until the next fetch_stream call (single consumer task).
static esp_err_t fetch_stream(const uint8_t **out_records, uint16_t *out_batch_len) {
  const int64_t deadline = esp_timer_get_time() + (int64_t)SPI_IRQ_WAIT_MS * 1000;
  if (s_suspended || !recovery_allows_traffic() || !s_bridge_alive) {
    return ESP_ERR_INVALID_STATE;
  }
  static uint8_t s_stream_tx[SPI_STREAM_FRAME_SIZE]; // stays zero; master clocks zeros out
  static uint8_t s_stream_rx[SPI_STREAM_FRAME_SIZE];

  spi_header_t header = {.sync = SPI_SYNC_BYTE,
                         .type = SPI_TYPE_CMD,
                         .category = SPI_CMD_CAT(SPI_ID_SYSTEM_STREAM),
                         .op = SPI_CMD_OP(SPI_ID_SYSTEM_STREAM),
                         .length = 0};

  uint8_t cmd_tx[SPI_FRAME_SIZE];
  memset(cmd_tx, 0, sizeof(cmd_tx));
  memcpy(cmd_tx, &header, sizeof(header));
  spi_frame_seal((spi_header_t *)cmd_tx, 0);

  esp_err_t ret = transport_send(cmd_tx, deadline);
  if (ret != ESP_OK)
    return ret;

  // Accept either a STREAM frame (data or empty) or a RESP (error status).
  ret = recv_frame(
      s_stream_tx, s_stream_rx, SPI_STREAM_FRAME_SIZE, SPI_ID_SYSTEM_STREAM, true, deadline);
  if (ret != ESP_OK) {
    s_transport_ready = false;
    return ret;
  }

  spi_header_t *resp = (spi_header_t *)s_stream_rx;
  if (resp->sync != SPI_SYNC_BYTE)
    return ESP_ERR_INVALID_RESPONSE;

  if (resp->type == SPI_TYPE_STREAM) {
    uint16_t batch_len = (uint16_t)s_stream_rx[sizeof(spi_header_t)] |
                         ((uint16_t)s_stream_rx[sizeof(spi_header_t) + 1] << 8);
    uint16_t cap = SPI_STREAM_FRAME_SIZE - sizeof(spi_header_t) - sizeof(uint16_t);
    if (batch_len > cap)
      batch_len = cap;
    // CRC covers the [u16 batch_len] + batch_len record bytes. Clamping first
    // keeps the recompute inside s_stream_rx; a corrupted batch_len then fails
    // the check (its CRC was computed over the real, unclamped value).
    if (!spi_frame_valid(resp, (uint16_t)(sizeof(uint16_t) + batch_len)))
      return ESP_ERR_INVALID_CRC;
    if (out_records != NULL)
      *out_records = s_stream_rx + sizeof(spi_header_t) + sizeof(uint16_t);
    if (out_batch_len != NULL)
      *out_batch_len = batch_len;
    return ESP_OK;
  }

  if (resp->type == SPI_TYPE_RESP && resp->length >= SPI_RESP_STATUS_SIZE) {
    if (!spi_frame_valid(resp, resp->length))
      return ESP_ERR_INVALID_CRC;
    spi_status_t status = (spi_status_t)s_stream_rx[sizeof(spi_header_t)];
    return status_to_err(status);
  }

  return ESP_ERR_INVALID_RESPONSE;
}

static void stream_task(void *arg) {
  while (1) {
    atomic_fetch_add(&s_stream_epoch, 1);
    if (!has_any_stream_cb()) {
      vTaskDelay(pdMS_TO_TICKS(SPI_STREAM_IDLE_MS)); // persist and idle; never self-delete
      continue;
    }

    // Queue behind an active packet instead of repeatedly missing its short idle gap.
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(SPI_MUTEX_TIMEOUT_MS)) != pdTRUE) {
      vTaskDelay(pdMS_TO_TICKS(SPI_STREAM_POLL_MS));
      continue;
    }

    uint32_t generation = spi_bridge_link_generation();
    const uint8_t *records = NULL;
    uint16_t batch_len = 0;
    esp_err_t ret = fetch_stream(&records, &batch_len);
    xSemaphoreGive(s_spi_mutex);
    if (ret != ESP_OK || batch_len == 0 || records == NULL) {
      vTaskDelay(pdMS_TO_TICKS(SPI_STREAM_IDLE_MS));
      continue;
    }

    // Unpack [u16 op][u8 len][data]... and dispatch each record to its callback,
    // exactly as if it had arrived in its own frame.
    uint16_t off = 0;
    while (off + 3u <= batch_len) {
      if (generation != spi_bridge_link_generation())
        break;
      uint16_t op = (uint16_t)records[off] | ((uint16_t)records[off + 1] << 8);
      uint8_t rec_len = records[off + 2];
      if ((uint32_t)off + 3u + rec_len > batch_len)
        break; // truncated/malformed — stop
      spi_stream_cb_t cb = get_stream_cb(op);
      if (cb != NULL)
        cb(op, records + off + 3, rec_len);
      off += 3u + rec_len;
    }
    vTaskDelay(pdMS_TO_TICKS(SPI_STREAM_YIELD_MS));
  }
}

static esp_err_t
retain_failure(spi_id_t command, spi_bridge_phase_t phase, int64_t started, esp_err_t error) {
  if (error == ESP_OK || (phase == SPI_BRIDGE_PHASE_PEER && error == ESP_ERR_INVALID_STATE))
    return error;
  spi_bridge_failure_group_t group = SPI_BRIDGE_FAILURE_OTHER;
  if (command == SPI_ID_BOARD_NEGOTIATE || command == SPI_ID_BOARD_STATE ||
      command == SPI_ID_BOARD_SET)
    group = SPI_BRIDGE_FAILURE_BOARD;
  else if (SPI_CMD_CAT(command) == SPI_CAT_ETHERNET) {
    if (command == SPI_ID_ETHERNET_STOP)
      return error;
    group = SPI_BRIDGE_FAILURE_ETHERNET;
  }
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_failure_lock);
  uint32_t count = s_failures[group].count;
  if (count < UINT32_MAX)
    ++count;
  if (s_failures[group].count == 0)
    s_failures[group] = (spi_bridge_failure_t){.command = command,
                                               .phase = phase,
                                               .error = error,
                                               .time_us = now,
                                               .elapsed_us = now - started};
  s_failures[group].count = count;
  portEXIT_CRITICAL(&s_failure_lock);
  return error;
}
