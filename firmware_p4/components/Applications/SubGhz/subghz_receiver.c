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

#include "subghz_receiver.h"

#include <string.h>
#include <stdatomic.h>

#include "driver/gpio.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_encoder.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sys_prio.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "cc1101.h"
#include "cc1101_rf_path.h"
#include "pin_def.h"
#include "led_control.h"
#include "subghz_protocol_registry.h"
#include "subghz_analyzer.h"
#include "subghz_storage.h"
#include "subghz_raw_file.h"
#include "subghz_protocol_serializer.h"
#include "subghz_transmitter.h"
#include "resource_mgr.h"
#include "subghz_capture.h"

static const char *TAG = "SUBGHZ_RX";

// Only the worker releases this grant, after RMT and DMA have stopped.
static res_handle_t s_rx_res = RES_HANDLE_NONE;

#define RMT_RESOLUTION_HZ      1000000
#define RX_BUFFER_SIZE         1024
#define RAW_RX_BUFFER_SIZE     4096
#define DECODE_BUFFER_FACTOR   2
#define MIN_PULSE_NS           1000
#define SOFTWARE_FILTER_US     15
#define MAX_PULSE_NS           30000000
#define RMT_DMA_ALIGNMENT      64
#define RX_QUEUE_DEPTH         1
#define RAW_RING_BLOCKS        16
#define READ_RING_BLOCKS       32
#define READ_OVERLAP_PULSES    1024
#define RAW_FINISH_WAIT_MS     100
#define RAW_GATE_TAIL_MS       1000
#define RX_QUEUE_TIMEOUT_MS    25
#define HOP_INTERVAL_MS        100
#define HOP_SIGNAL_HOLD_MS     1000
#define HOP_RSSI_THRESHOLD_DBM (-90)
#define CAPTURE_TEXT_SIZE      65536
#define RX_TASK_STACK_SIZE     8192
#define RX_TASK_PRIORITY       SYS_PRIO_SERVICE_HI
#define RX_TASK_CORE           SYS_CORE_RADIO
#define FILENAME_BUF_SIZE      32
#define HEX_BUF_SIZE           65
#define MAX_HEX_BYTES          32
#define RAW_PREVIEW_COUNT      20
#define DEFAULT_FREQ           433920000
#define CLEANUP_RETRY_MS       100
#define BURST_MAX_PULSES       8192
#define BURST_MAX_FRAMES       128
#define BURST_MAX_CANDIDATES   32
#define BURST_MIN_PULSES       8
#define BURST_QUIET_MS         350
#define BURST_MAX_MS           10000
#define RSSI_POLL_MS           50
#define RSSI_NOISE_MARGIN_DB   8
#define RSSI_NOISE_WEIGHT      8
#define RSSI_FLOOR_DBM         (-130)
#define UNKNOWN_MIN_PULSE_US   80U
#define UNKNOWN_MAX_PULSE_US   4000U
#define UNKNOWN_MAX_RATIO      8U
#define UNKNOWN_MIN_RUN        16U
#define CC1101_STATUS_READ     0x40U
#define SAVE_TASK_STACK_SIZE   4096

typedef struct {
  subghz_data_t data;
  char name[32];
  uint32_t matches;
} subghz_rx_candidate_t;

typedef struct {
  int32_t pulses[BURST_MAX_PULSES];
  size_t ends[BURST_MAX_FRAMES];
  bool segment_starts[BURST_MAX_FRAMES];
  size_t count;
  size_t frames;
  TickType_t started;
  TickType_t last_activity;
  bool is_limited;
  uint32_t rejected_bursts;
  subghz_rx_candidate_t candidates[BURST_MAX_CANDIDATES];
} subghz_rx_burst_t;

typedef struct {
  subghz_rx_history_entry_t entry;
  char *text;
  size_t length;
} subghz_rx_history_slot_t;

static const uint32_t HOP_FREQUENCIES[] = {
    315000000, 390000000, 430500000, 433920000, 434420000, 868350000};
#define HOP_FREQUENCIES_COUNT (sizeof(HOP_FREQUENCIES) / sizeof(HOP_FREQUENCIES[0]))

typedef enum {
  SUBGHZ_RX_IDLE = 0,
  SUBGHZ_RX_RUNNING,
  SUBGHZ_RX_STOPPING,
} subghz_rx_state_t;

static atomic_uint s_state;
static atomic_int s_error;
static atomic_bool s_finish_requested;
static atomic_bool s_raw_recording;
static atomic_int s_raw_threshold;
static subghz_mode_t s_rx_mode = SUBGHZ_MODE_SCAN;
static cc1101_preset_t s_rx_preset = CC1101_PRESET_OOK_800KHZ;
static cc1101_radio_config_t s_rx_radio;
static uint32_t s_rx_freq = DEFAULT_FREQ;
static bool s_is_hopping_active = false;
static int s_hop_idx = 0;
static char *s_capture_text;
static size_t s_capture_length;
static bool s_discard_capture;

typedef struct {
  rmt_symbol_word_t *symbols;
  rmt_symbol_word_t *dma;
  size_t dma_size;
  size_t counts[RAW_RING_BLOCKS];
  atomic_uint head;
  atomic_uint tail;
  atomic_int error;
  atomic_bool stopping;
  atomic_bool accepting;
  atomic_bool qualified;
  rmt_receive_config_t config;
} subghz_raw_rx_t;
static subghz_raw_rx_t s_raw_rx;
static subghz_raw_file_t *s_raw_capture;

static struct {
  subghz_capture_t *capture;
  rmt_symbol_word_t *dma;
  size_t dma_size;
  rmt_receive_config_t config;
  atomic_uint event_sequence;
  atomic_uint arm_sequence;
  atomic_int error;
  atomic_bool stopping;
  uint64_t max_decode_us;
  atomic_uint high_water;
} s_read_rx;

static esp_err_t arm_read_capture(rmt_channel_handle_t channel,
                                  void *buffer,
                                  size_t size,
                                  const rmt_receive_config_t *config) {
  if (s_rx_mode != SUBGHZ_MODE_RAW)
    atomic_fetch_add(&s_read_rx.arm_sequence, 1);
  return rmt_receive(channel, buffer, size, config);
}

static esp_err_t read_capture_error(void) {
  esp_err_t error = atomic_load(&s_read_rx.error);
  return error != ESP_OK ? error : subghz_capture_error(s_read_rx.capture);
}

static rmt_channel_handle_t s_rx_channel = NULL;
static QueueHandle_t s_rx_queue = NULL;

#define RESULT_LOCK_TIMEOUT_MS 20
static _Atomic(SemaphoreHandle_t) s_result_mutex;
static subghz_rx_result_t s_latest;
static uint32_t s_result_seq = 0;
static subghz_rx_progress_t s_progress;
static subghz_rx_history_slot_t *s_history;
static subghz_rx_history_status_t s_history_status;
static bool s_is_saving;
static uint32_t s_save_sequence;
static esp_err_t s_save_error;
static char s_save_name[sizeof(s_latest.save_name)];

typedef struct {
  bool recording;
  bool has_above;
  int16_t threshold;
  TickType_t last_above;
} raw_gate_t;

static bool raw_threshold_valid(int16_t threshold) {
  return threshold == SUBGHZ_RAW_RSSI_OFF ||
         (threshold >= SUBGHZ_RAW_RSSI_MIN && threshold <= SUBGHZ_RAW_RSSI_MAX);
}

static bool
raw_gate_sample(raw_gate_t *gate, bool recording, int16_t threshold, TickType_t now, int16_t rssi) {
  if (!recording || !gate->recording || gate->threshold != threshold)
    gate->has_above = false;
  gate->recording = recording;
  gate->threshold = threshold;
  if (!recording)
    return false;
  if (threshold == SUBGHZ_RAW_RSSI_OFF)
    return true;
  if (rssi >= threshold) {
    gate->has_above = true;
    gate->last_above = now;
  }
  return gate->has_above && now - gate->last_above < pdMS_TO_TICKS(RAW_GATE_TAIL_MS);
}

static void clear_history(void) {
  if (s_history != NULL) {
    for (uint32_t i = 0; i < s_history_status.count; ++i)
      free(s_history[i].text);
    free(s_history);
    s_history = NULL;
  }
  s_history_status = (subghz_rx_history_status_t){0};
}

bool subghz_receiver_history_status(subghz_rx_history_status_t *out_status) {
  if (out_status == NULL || s_result_mutex == NULL ||
      xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return false;
  *out_status = s_history_status;
  xSemaphoreGive(s_result_mutex);
  return true;
}

bool subghz_receiver_history_get(uint32_t index, subghz_rx_history_entry_t *out_entry) {
  if (out_entry == NULL || s_result_mutex == NULL ||
      xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return false;
  bool has_entry = s_history != NULL && index < s_history_status.count;
  if (has_entry) {
    *out_entry = s_history[index].entry;
    out_entry->result.data.protocol_name = out_entry->result.name_buf;
  }
  xSemaphoreGive(s_result_mutex);
  return has_entry;
}

static bool same_signal(const subghz_rx_result_t *first, const subghz_rx_result_t *second) {
  return first->decoded && second->decoded && first->freq == second->freq &&
         first->radio.preset == second->radio.preset &&
         first->radio.mdmcfg4 == second->radio.mdmcfg4 &&
         first->radio.mdmcfg3 == second->radio.mdmcfg3 &&
         first->radio.deviatn == second->radio.deviatn &&
         first->radio.agcctrl2 == second->radio.agcctrl2 &&
         first->data.raw_value == second->data.raw_value &&
         first->data.bit_count == second->data.bit_count &&
         first->data.serial == second->data.serial && first->data.btn == second->data.btn &&
         strcmp(first->data.key_text, second->data.key_text) == 0 &&
         strcmp(first->name_buf, second->name_buf) == 0;
}

static void retain_history(void) {
  if (s_history == NULL || s_capture_text == NULL)
    return;
  for (uint32_t i = 0; i < s_history_status.count; ++i) {
    subghz_rx_history_entry_t *entry = &s_history[i].entry;
    if (!same_signal(&entry->result, &s_latest))
      continue;
    if (entry->receptions < UINT32_MAX)
      ++entry->receptions;
    entry->result.rssi_dbm = s_latest.rssi_dbm;
    entry->result.has_rssi = s_latest.has_rssi;
    if (UINT32_MAX - entry->result.matching_frames >= s_latest.matching_frames)
      entry->result.matching_frames += s_latest.matching_frames;
    ++s_history_status.revision;
    free(s_capture_text);
    s_capture_text = NULL;
    s_capture_length = 0;
    return;
  }
  if (s_history_status.count == SUBGHZ_RX_HISTORY_CAPACITY) {
    s_history_status.is_full = true;
    return;
  }
  subghz_rx_history_slot_t *slot = &s_history[s_history_status.count++];
  slot->entry = (subghz_rx_history_entry_t){.result = s_latest, .receptions = 1};
  slot->entry.result.data.protocol_name = slot->entry.result.name_buf;
  snprintf(slot->entry.result.save_name,
           sizeof(slot->entry.result.save_name),
           "%s_%lu",
           s_latest.decoded ? "Signal" : "RAW",
           (unsigned long)s_latest.seq);
  slot->text = s_capture_text;
  slot->length = s_capture_length;
  s_capture_text = NULL;
  s_capture_length = 0;
  ++s_history_status.revision;
  s_history_status.is_full = s_history_status.count == SUBGHZ_RX_HISTORY_CAPACITY;
}

static void update_progress(const subghz_rx_burst_t *burst,
                            subghz_rx_phase_t phase,
                            TickType_t now,
                            bool has_rssi,
                            int16_t rssi) {
  if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return;
  s_progress.phase = phase;
  s_progress.frequency_hz = s_rx_freq;
  s_progress.elapsed_ms = burst->count ? (now - burst->started) * portTICK_PERIOD_MS : 0;
  s_progress.pulse_count = burst->count;
  s_progress.frame_count = burst->frames;
  s_progress.is_limited = burst->is_limited;
  if (burst->count == 0)
    s_progress.has_capture_rssi = false;
  s_progress.raw_recording = s_rx_mode == SUBGHZ_MODE_RAW && atomic_load(&s_raw_recording);
  s_progress.raw_gate_open = s_rx_mode == SUBGHZ_MODE_RAW && atomic_load(&s_raw_rx.accepting);
  s_progress.raw_threshold_dbm = atomic_load(&s_raw_threshold);
  s_progress.rejected_bursts = burst->rejected_bursts;
  if (has_rssi) {
    if (burst->count && (!s_progress.has_capture_rssi || rssi > s_progress.capture_rssi_dbm)) {
      s_progress.capture_rssi_dbm = rssi;
      s_progress.has_capture_rssi = true;
    }
    if (s_progress.rssi_count == SUBGHZ_RX_RSSI_SAMPLES) {
      memmove(s_progress.rssi_dbm,
              s_progress.rssi_dbm + 1,
              (SUBGHZ_RX_RSSI_SAMPLES - 1) * sizeof(s_progress.rssi_dbm[0]));
    } else {
      ++s_progress.rssi_count;
    }
    s_progress.rssi_dbm[s_progress.rssi_count - 1] = rssi;
    ++s_progress.rssi_sequence;
  }
  xSemaphoreGive(s_result_mutex);
}

bool subghz_receiver_get_progress(subghz_rx_progress_t *out_progress) {
  if (out_progress == NULL || s_result_mutex == NULL ||
      xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return false;
  *out_progress = s_progress;
  xSemaphoreGive(s_result_mutex);
  return true;
}

static void record_failure(esp_err_t error);

static void publish_rx_result(bool decoded,
                              const subghz_data_t *data,
                              const subghz_analyzer_result_t *analysis,
                              const char *save_name,
                              uint32_t matching_frames) {
  if (s_result_mutex == NULL)
    return;
  if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return;

  bool read_invalid = s_rx_mode != SUBGHZ_MODE_RAW &&
                      (s_state != SUBGHZ_RX_RUNNING || read_capture_error() != ESP_OK);
  if (s_discard_capture || read_invalid) {
    if (read_invalid) {
      free(s_capture_text);
      s_capture_text = NULL;
      s_capture_length = 0;
    }
    xSemaphoreGive(s_result_mutex);
    return;
  }
  s_result_seq++;
  if (s_result_seq == 0)
    ++s_result_seq;
  s_latest.seq = s_result_seq;
  s_latest.decoded = decoded;
  s_latest.freq = s_rx_freq;
  s_latest.is_limited = s_progress.is_limited;
  s_latest.pulse_count = s_progress.pulse_count;
  s_latest.frame_count = s_progress.frame_count;
  s_latest.matching_frames = matching_frames;
  s_latest.elapsed_ms = s_progress.elapsed_ms;
  s_latest.radio = s_rx_radio;
  s_latest.has_rssi = s_progress.has_capture_rssi;
  s_latest.rssi_dbm = s_progress.capture_rssi_dbm;
  if (save_name != NULL)
    strlcpy(s_latest.save_name, save_name, sizeof(s_latest.save_name));
  else
    s_latest.save_name[0] = '\0';

  if (data != NULL) {
    s_latest.data = *data;
    if (data->protocol_name != NULL)
      strlcpy(s_latest.name_buf, data->protocol_name, sizeof(s_latest.name_buf));
    else
      s_latest.name_buf[0] = '\0';
  } else {
    memset(&s_latest.data, 0, sizeof(s_latest.data));
    s_latest.name_buf[0] = '\0';
  }
  s_latest.data.protocol_name = s_latest.name_buf;

  if (analysis != NULL && !s_latest.data.is_format_only)
    s_latest.analysis = *analysis;
  else
    memset(&s_latest.analysis, 0, sizeof(s_latest.analysis));

  if (s_rx_mode == SUBGHZ_MODE_READ)
    retain_history();
  xSemaphoreGive(s_result_mutex);
}

static bool
retain_capture(const int32_t *pulses, size_t count, const subghz_data_t *data, uint32_t te) {
  char *text = heap_caps_malloc(CAPTURE_TEXT_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (text == NULL) {
    ESP_LOGE(TAG, "Cannot allocate pending capture");
    record_failure(ESP_ERR_NO_MEM);
    return false;
  }
  size_t length =
      data != NULL
          ? subghz_protocol_serialize_decoded(data, s_rx_freq, te, text, CAPTURE_TEXT_SIZE)
          : subghz_protocol_serialize_raw(pulses, count, s_rx_freq, text, CAPTURE_TEXT_SIZE);
  if (length == 0 || length >= CAPTURE_TEXT_SIZE) {
    free(text);
    record_failure(ESP_ERR_INVALID_SIZE);
    return false;
  }
  text[length] = '\0';
  if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE) {
    free(text);
    record_failure(ESP_ERR_TIMEOUT);
    return false;
  }
  bool is_retained =
      !s_discard_capture && (s_rx_mode == SUBGHZ_MODE_RAW ||
                             (s_state == SUBGHZ_RX_RUNNING && read_capture_error() == ESP_OK));
  if (is_retained) {
    free(s_capture_text);
    s_capture_text = text;
    s_capture_length = length;
  } else {
    free(text);
  }
  xSemaphoreGive(s_result_mutex);
  return is_retained;
}

static bool subghz_rx_done_callback(rmt_channel_handle_t channel,
                                    const rmt_rx_done_event_data_t *edata,
                                    void *user_data) {
  if (s_rx_mode == SUBGHZ_MODE_RAW) {
    unsigned head = atomic_load(&s_raw_rx.head);
    unsigned tail = atomic_load(&s_raw_rx.tail);
    if (edata->num_symbols > RAW_RX_BUFFER_SIZE) {
      atomic_store(&s_raw_rx.error, ESP_ERR_INVALID_SIZE);
      atomic_store(&s_raw_rx.stopping, true);
      return false;
    }
    /* Gate at DMA callback boundaries; closed blocks are never queued or written.
     * Already accepted blocks remain intact when RSSI falls or the limit changes. */
    bool qualified = edata->num_symbols && atomic_exchange(&s_raw_rx.qualified, false);
    if (edata->num_symbols && (atomic_load(&s_raw_rx.accepting) || qualified)) {
      if (head - tail == RAW_RING_BLOCKS) {
        atomic_store(&s_raw_rx.error, ESP_ERR_NO_MEM);
        atomic_store(&s_raw_rx.stopping, true);
        return false;
      }
      size_t slot = head % RAW_RING_BLOCKS;
      memcpy(s_raw_rx.symbols + slot * RAW_RX_BUFFER_SIZE,
             edata->received_symbols,
             edata->num_symbols * sizeof(rmt_symbol_word_t));
      s_raw_rx.counts[slot] = edata->num_symbols;
      atomic_store(&s_raw_rx.head, head + 1);
    }
    if (edata->flags.is_last && !atomic_load(&s_raw_rx.stopping) && s_state == SUBGHZ_RX_RUNNING) {
      esp_err_t error = rmt_receive(channel, s_raw_rx.dma, s_raw_rx.dma_size, &s_raw_rx.config);
      if (error != ESP_OK)
        atomic_store(&s_raw_rx.error, error);
    }
    return false;
  }
  if (atomic_load(&s_read_rx.stopping) || s_state != SUBGHZ_RX_RUNNING)
    return false;
  const subghz_capture_block_t block = {.symbols = edata->received_symbols,
                                        .count = edata->num_symbols,
                                        .event_sequence =
                                            atomic_fetch_add(&s_read_rx.event_sequence, 1) + 1,
                                        .arm_sequence = atomic_load(&s_read_rx.arm_sequence),
                                        .is_last = edata->flags.is_last};
  esp_err_t error = subghz_capture_push_isr(s_read_rx.capture, &block);
  unsigned queued = (unsigned)subghz_capture_queued(s_read_rx.capture);
  if (queued > atomic_load(&s_read_rx.high_water))
    atomic_store(&s_read_rx.high_water, queued);
  if (error == ESP_OK && edata->flags.is_last)
    error = arm_read_capture(channel, s_read_rx.dma, s_read_rx.dma_size, &s_read_rx.config);
  if (error != ESP_OK) {
    atomic_store(&s_read_rx.error, error);
    atomic_store(&s_read_rx.stopping, true);
  }
  BaseType_t high_task_wakeup = pdFALSE;
  QueueHandle_t queue = (QueueHandle_t)user_data;
  // Notification only: completed symbols are owned by the copied ring, never the DMA pointer.
  const rmt_rx_done_event_data_t notification = {0};
  xQueueSendFromISR(queue, &notification, &high_task_wakeup);
  return high_task_wakeup == pdTRUE;
}

static size_t decode_rmt_symbols(const rmt_symbol_word_t *symbols,
                                 size_t num_symbols,
                                 int32_t *decode_buffer,
                                 size_t decode_max) {
  size_t idx = 0;
  for (size_t i = 0; i < num_symbols; i++) {
    const rmt_symbol_word_t *sym = &symbols[i];
    if (sym->duration0 >= SOFTWARE_FILTER_US) {
      int32_t val = sym->level0 ? (int32_t)sym->duration0 : -(int32_t)sym->duration0;
      if (idx < decode_max) {
        decode_buffer[idx++] = val;
      }
    }
    if (sym->duration1 >= SOFTWARE_FILTER_US) {
      int32_t val = sym->level1 ? (int32_t)sym->duration1 : -(int32_t)sym->duration1;
      if (idx < decode_max) {
        decode_buffer[idx++] = val;
      }
    }
  }
  return idx;
}

static void log_recovered_bitstream(const subghz_analyzer_result_t *analysis) {
  if (analysis->bitstream_len == 0) {
    return;
  }

  char hex_buf[HEX_BUF_SIZE] = {0};
  size_t bytes_to_show = analysis->bitstream_len / 8;

  if (bytes_to_show > MAX_HEX_BYTES) {
    bytes_to_show = MAX_HEX_BYTES;
  }

  size_t offset = 0;

  for (size_t b = 0; b < bytes_to_show; b++) {
    int written =
        snprintf(&hex_buf[offset], sizeof(hex_buf) - offset, "%02X", analysis->bitstream[b]);
    if (written > 0) {
      offset += (size_t)written;
    }
  }

  ESP_LOGI(TAG, "Recovered Bitstream (Hex): %s...", hex_buf);
}

static bool decode_burst(subghz_rx_burst_t *burst, subghz_data_t *out, uint32_t *out_matches) {
  size_t candidates = 0;
  size_t start = 0;
  memset(burst->candidates, 0, sizeof(burst->candidates));
  for (size_t frame = 0; frame < burst->frames; ++frame) {
    if (s_state != SUBGHZ_RX_RUNNING)
      return false;
    subghz_data_t data = {0};
    size_t end = burst->ends[frame];
    bool decoded = subghz_protocol_registry_decode_all(burst->pulses + start, end - start, &data);
    start = end;
    if (!decoded || data.protocol_name == NULL)
      continue;
    size_t candidate = 0;
    for (; candidate < candidates; ++candidate) {
      subghz_rx_candidate_t *entry = &burst->candidates[candidate];
      if (entry->data.raw_value == data.raw_value && entry->data.bit_count == data.bit_count &&
          entry->data.serial == data.serial && entry->data.btn == data.btn &&
          strcmp(entry->data.key_text, data.key_text) == 0 &&
          strcmp(entry->name, data.protocol_name) == 0)
        break;
    }
    if (candidate == candidates) {
      if (candidates == BURST_MAX_CANDIDATES)
        continue;
      subghz_rx_candidate_t *entry = &burst->candidates[candidates++];
      entry->data = data;
      strlcpy(entry->name, data.protocol_name, sizeof(entry->name));
      entry->data.protocol_name = entry->name;
    }
    ++burst->candidates[candidate].matches;
  }
  size_t best = 0;
  bool is_tie = false;
  for (size_t i = 1; i < candidates; ++i) {
    if (burst->candidates[i].matches > burst->candidates[best].matches) {
      best = i;
      is_tie = false;
    } else if (burst->candidates[i].matches == burst->candidates[best].matches) {
      is_tie = true;
    }
  }
  if (candidates && !is_tie) {
    *out = burst->candidates[best].data;
    *out_matches = burst->candidates[best].matches;
    return true;
  }
  // Fallback may cross partial callbacks only within one continuous acquisition.
  // A LAST/arm boundary is not a measured idle pulse and cannot be fabricated by concatenation.
  if (!candidates) {
    bool found = false;
    start = 0;
    for (size_t frame = 1; frame <= burst->frames; ++frame) {
      if (frame != burst->frames && !burst->segment_starts[frame])
        continue;
      if (s_state != SUBGHZ_RX_RUNNING)
        return false;
      size_t end = burst->ends[frame - 1];
      subghz_data_t data = {0};
      if (subghz_protocol_registry_decode_all(burst->pulses + start, end - start, &data) &&
          data.protocol_name != NULL) {
        if (found && (out->raw_value != data.raw_value || out->bit_count != data.bit_count ||
                      out->serial != data.serial || out->btn != data.btn ||
                      strcmp(out->key_text, data.key_text) != 0 ||
                      strcmp(out->protocol_name, data.protocol_name) != 0))
          return false;
        if (!found)
          *out = data;
        found = true;
        ++*out_matches;
      }
      start = end;
    }
    return found;
  }
  return false;
}

static bool has_signal_timing(const int32_t *pulses, size_t count) {
  size_t run = 0;
  uint64_t previous = 0;
  bool was_high = false;
  for (size_t i = 0; i < count; ++i) {
    int64_t pulse = pulses[i];
    uint64_t duration = pulse < 0 ? (uint64_t)-pulse : (uint64_t)pulse;
    bool is_high = pulse > 0;
    if (duration < UNKNOWN_MIN_PULSE_US || duration > UNKNOWN_MAX_PULSE_US) {
      run = 0;
      continue;
    }
    if (run && is_high != was_high && duration <= previous * UNKNOWN_MAX_RATIO &&
        previous <= duration * UNKNOWN_MAX_RATIO) {
      ++run;
    } else {
      run = 1;
    }
    if (run >= UNKNOWN_MIN_RUN)
      return true;
    previous = duration;
    was_high = is_high;
  }
  return false;
}

static void reset_noise_burst(subghz_rx_burst_t *burst) {
  burst->count = 0;
  burst->frames = 0;
  burst->started = 0;
  burst->last_activity = 0;
  burst->is_limited = false;
  if (burst->rejected_bursts < UINT32_MAX)
    ++burst->rejected_bursts;
}

static void retain_burst_overlap(subghz_rx_burst_t *burst) {
  size_t start = burst->count > READ_OVERLAP_PULSES ? burst->count - READ_OVERLAP_PULSES : 0;
  for (size_t frame = 1; frame < burst->frames; ++frame)
    if (burst->segment_starts[frame] && burst->ends[frame - 1] > start)
      start = burst->ends[frame - 1];
  size_t frames = 0;
  for (size_t frame = 0; frame < burst->frames; ++frame) {
    if (burst->ends[frame] > start) {
      burst->ends[frames] = burst->ends[frame] - start;
      burst->segment_starts[frames] = frames == 0;
      ++frames;
    }
  }
  burst->count -= start;
  memmove(burst->pulses, burst->pulses + start, burst->count * sizeof(*burst->pulses));
  burst->frames = frames;
  burst->is_limited = false;
}

static bool handle_scan_mode(subghz_rx_burst_t *burst) {
  const int32_t *decode_buffer = burst->pulses;
  size_t decode_idx = burst->count;
  uint32_t matches = 0;
  subghz_data_t decoded = {0};

  uint64_t decode_started = esp_timer_get_time();
  bool is_decoded = decode_burst(burst, &decoded, &matches);
  uint64_t elapsed = (uint64_t)esp_timer_get_time() - decode_started;
  if (elapsed > s_read_rx.max_decode_us)
    s_read_rx.max_decode_us = elapsed;
  esp_err_t capture_error = read_capture_error();
  if (capture_error != ESP_OK) {
    record_failure(capture_error);
    return true;
  }
  if (s_state != SUBGHZ_RX_RUNNING)
    return true;
  if (s_rx_mode == SUBGHZ_MODE_READ && burst->candidates[0].matches) {
    subghz_analyzer_result_t analysis = {0};
    subghz_analyzer_process(decode_buffer, decode_idx, &analysis);
    for (size_t i = 0; i < BURST_MAX_CANDIDATES && burst->candidates[i].matches; ++i) {
      subghz_rx_history_status_t history;
      if (s_state != SUBGHZ_RX_RUNNING || !subghz_receiver_history_status(&history) ||
          history.is_full)
        break;
      subghz_rx_candidate_t *candidate = &burst->candidates[i];
      if (!retain_capture(decode_buffer, decode_idx, &candidate->data, candidate->data.te_us))
        break;
      publish_rx_result(true, &candidate->data, &analysis, "Signal", candidate->matches);
    }
    ESP_LOGI(TAG, "Read history updated from %u RF blocks", (unsigned)burst->frames);
    led_signal_info();
    return true;
  }
  if (is_decoded) {
    subghz_analyzer_result_t analysis = {0};
    if (decoded.is_format_only) {
      ESP_LOGI(TAG,
               "Format only: %s | Bits: %u | Freq: %lu",
               decoded.protocol_name,
               (unsigned)decoded.bit_count,
               (unsigned long)s_rx_freq);
    } else {
      ESP_LOGI(TAG,
               "DECODED: Protocol: %s | Serial: 0x%lX | Btn: 0x%X | Bits: %d | Freq: %lu",
               decoded.protocol_name,
               decoded.serial,
               decoded.btn,
               decoded.bit_count,
               (unsigned long)s_rx_freq);
      subghz_analyzer_process(decode_buffer, decode_idx, &analysis);
    }
    if (s_state != SUBGHZ_RX_RUNNING)
      return true;
    if (retain_capture(decode_buffer, decode_idx, &decoded, analysis.estimated_te)) {
      publish_rx_result(true, &decoded, &analysis, "Signal", matches);
      led_signal_info();
    }
    return true;
  }

  if (!s_finish_requested && !has_signal_timing(decode_buffer, decode_idx)) {
    ESP_LOGD(TAG, "Discarded noise burst: %u pulses; continuing RX", (unsigned)decode_idx);
    return false;
  }

  subghz_analyzer_result_t analysis = {0};
  subghz_analyzer_process(decode_buffer, decode_idx, &analysis);
  if (s_state == SUBGHZ_RX_RUNNING) {
    ESP_LOGW(TAG,
             "Unknown Signal: TE ~%luus | Peaks: %s | Count: %d | Freq: %lu",
             (unsigned long)analysis.estimated_te,
             analysis.modulation_hint != NULL ? analysis.modulation_hint : "Unknown",
             (int)decode_idx,
             (unsigned long)s_rx_freq);

    if (retain_capture(decode_buffer, decode_idx, NULL, 0))
      publish_rx_result(false, NULL, &analysis, "RAW", 0);
    log_recovered_bitstream(&analysis);
    led_signal_warning(); // captured RF but no known protocol matched
  }

  size_t preview = decode_idx > RAW_PREVIEW_COUNT ? RAW_PREVIEW_COUNT : decode_idx;
  ESP_LOGD(TAG, "RAW preview (%d of %d pulses):", (int)preview, (int)decode_idx);
  for (size_t k = 0; k < preview; k++) {
    ESP_LOGD(TAG, "  [%d] %ld", (int)k, (long)decode_buffer[k]);
  }
  return true;
}

static esp_err_t handle_frequency_hopping(TickType_t *last_hop_time) {
  uint32_t next_index = (s_hop_idx + 1) % HOP_FREQUENCIES_COUNT;
  uint32_t frequency = HOP_FREQUENCIES[next_index];
  esp_err_t error = cc1101_set_frequency(frequency);
  if (error == ESP_OK)
    error = cc1101_enter_rx_mode();
  if (error != ESP_OK)
    return error;
  s_hop_idx = next_index;
  s_rx_freq = frequency;
  *last_hop_time = xTaskGetTickCount();
  ESP_LOGD(TAG, "Hopping to: %lu Hz", (unsigned long)frequency);
  return ESP_OK;
}

static void record_failure(esp_err_t error) {
  int expected = ESP_OK;
  if (error != ESP_OK && atomic_compare_exchange_strong(&s_error, &expected, error)) {
    ESP_LOGE(TAG, "Reception stopped: %s", esp_err_to_name(error));
    led_signal_error();
  }
}

static void subghz_rx_task(void *pvParameters) {
  ESP_LOGI(TAG,
           "Starting RMT RX Task - Mode: %s, Preset: %d, Freq: %lu",
           s_rx_mode == SUBGHZ_MODE_RAW ? "RAW" : "SCAN",
           (int)s_rx_preset,
           (unsigned long)s_rx_freq);

  rmt_symbol_word_t *raw_symbols = NULL;
  subghz_rx_burst_t *burst = NULL;
  int32_t *decode_buffer = NULL;
  esp_err_t err = ESP_OK;
  bool is_channel_enabled = false;
  bool has_radio_config = false;
  subghz_raw_file_t *raw_file = NULL;
  bool raw_finished = false;
  subghz_capture_block_t read_block = {0};
  subghz_capture_block_t previous_read = {0};
  bool has_read_block = false;
  bool has_previous_read = false;

  size_t raw_symbol_capacity = s_rx_mode == SUBGHZ_MODE_RAW ? RAW_RX_BUFFER_SIZE : RX_BUFFER_SIZE;
  size_t raw_symbols_size = sizeof(rmt_symbol_word_t) * raw_symbol_capacity;

  rmt_rx_channel_config_t rx_channel_cfg = {
      .clk_src = RMT_CLK_SRC_DEFAULT,
      .resolution_hz = RMT_RESOLUTION_HZ,
      .mem_block_symbols = raw_symbol_capacity,
      .gpio_num = GPIO_CC1101_GDO0_PIN,
      .flags.invert_in = false,
      .flags.with_dma = true,
  };

  err = rmt_new_rx_channel(&rx_channel_cfg, &s_rx_channel);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "rmt_new_rx_channel failed: %s", esp_err_to_name(err));
    goto cleanup;
  }

  s_rx_queue = xQueueCreate(RX_QUEUE_DEPTH, sizeof(rmt_rx_done_event_data_t));
  if (s_rx_queue == NULL) {
    ESP_LOGE(TAG, "Failed to allocate RX queue");
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  rmt_rx_event_callbacks_t cbs = {
      .on_recv_done = subghz_rx_done_callback,
  };
  err = rmt_rx_register_event_callbacks(s_rx_channel, &cbs, s_rx_queue);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "rmt_rx_register_event_callbacks failed: %s", esp_err_to_name(err));
    goto cleanup;
  }
  rmt_receive_config_t receive_config = {
      .signal_range_min_ns = MIN_PULSE_NS,
      .signal_range_max_ns = MAX_PULSE_NS,
  };

  rmt_rx_done_event_data_t rx_data;

  // IDF 6.1 RMT RX supports external DMA buffers and invalidates their cache before callbacks.
  raw_symbols = heap_caps_aligned_alloc(
      RMT_DMA_ALIGNMENT, raw_symbols_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (raw_symbols == NULL) {
    ESP_LOGE(TAG, "Failed to allocate RMT RX buffer");
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  burst = heap_caps_malloc(sizeof(*burst), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (burst == NULL) {
    ESP_LOGE(TAG, "Failed to allocate decode buffer");
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  memset(burst, 0, sizeof(*burst));
  decode_buffer = burst->pulses;
  if (s_rx_mode == SUBGHZ_MODE_RAW) {
    memset(&s_raw_rx, 0, sizeof(s_raw_rx));
    atomic_store(&s_raw_rx.accepting,
                 atomic_load(&s_raw_recording) &&
                     atomic_load(&s_raw_threshold) == SUBGHZ_RAW_RSSI_OFF);
    s_raw_rx.symbols =
        heap_caps_malloc(RAW_RING_BLOCKS * RAW_RX_BUFFER_SIZE * sizeof(rmt_symbol_word_t),
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_raw_rx.symbols == NULL) {
      ESP_LOGE(TAG, "Cannot allocate RAW SD ring");
      err = ESP_ERR_NO_MEM;
      goto cleanup;
    }
    receive_config.flags.en_partial_rx = true;
    s_raw_rx.dma = raw_symbols;
    s_raw_rx.dma_size = raw_symbols_size;
    s_raw_rx.config = receive_config;
  } else {
    memset(&s_read_rx, 0, sizeof(s_read_rx));
    err = subghz_capture_create(RX_BUFFER_SIZE, READ_RING_BLOCKS, &s_read_rx.capture);
    if (err != ESP_OK)
      goto cleanup;
    receive_config.flags.en_partial_rx = true;
    s_read_rx.dma = raw_symbols;
    s_read_rx.dma_size = raw_symbols_size;
    s_read_rx.config = receive_config;
  }
  if (s_state != SUBGHZ_RX_RUNNING)
    goto cleanup;
  err = cc1101_init();
  if (err != ESP_OK)
    goto cleanup;
  has_radio_config = true;
  err = cc1101_set_radio_config(&s_rx_radio, s_rx_freq);
  if (err != ESP_OK)
    goto cleanup;
  err = rmt_enable(s_rx_channel);
  if (err != ESP_OK)
    goto cleanup;
  is_channel_enabled = true;
  ESP_LOGI(TAG, "Waiting for signals...");

  err = arm_read_capture(s_rx_channel, raw_symbols, raw_symbols_size, &receive_config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "rmt_receive failed: %s", esp_err_to_name(err));
    goto cleanup;
  }
  if (s_rx_mode != SUBGHZ_MODE_RAW)
    ESP_LOGI(TAG,
             "Read armed freq=%lu preset=%d ring=%u",
             (unsigned long)s_rx_freq,
             (int)s_rx_preset,
             READ_RING_BLOCKS);

  TickType_t last_hop_time = xTaskGetTickCount();
  const TickType_t hop_interval = pdMS_TO_TICKS(HOP_INTERVAL_MS);
  TickType_t last_rssi = xTaskGetTickCount() - pdMS_TO_TICKS(RSSI_POLL_MS);
  int16_t noise_floor = RSSI_FLOOR_DBM;
  bool has_noise_floor = false;
  bool is_signal_hold = false;
  TickType_t hold_started = last_hop_time;
  raw_gate_t raw_gate = {0};

  while (s_state == SUBGHZ_RX_RUNNING) {
    TickType_t now = xTaskGetTickCount();
    if (now - last_rssi >= pdMS_TO_TICKS(RSSI_POLL_MS)) {
      uint8_t raw_rssi;
      err = cc1101_get_register(CC1101_RSSI | CC1101_STATUS_READ, &raw_rssi);
      if (err != ESP_OK)
        break;
      int16_t rssi = (int16_t)cc1101_convert_rssi(raw_rssi);
      if (s_rx_mode == SUBGHZ_MODE_RAW) {
        bool accepting = raw_gate_sample(
            &raw_gate, atomic_load(&s_raw_recording), atomic_load(&s_raw_threshold), now, rssi);
        atomic_store(&s_raw_rx.accepting, accepting);
        /* A partial DMA block may arrive after the one-second tail. Retain a
         * block that overlapped an open gate rather than dropping its burst. */
        if (accepting)
          atomic_store(&s_raw_rx.qualified, true);
      }
      if (s_is_hopping_active && !burst->count && !is_signal_hold &&
          rssi > HOP_RSSI_THRESHOLD_DBM) {
        is_signal_hold = true;
        hold_started = now;
      }
      if (!has_noise_floor) {
        noise_floor = rssi;
        has_noise_floor = true;
      } else if (burst->count == 0) {
        noise_floor = (noise_floor * (RSSI_NOISE_WEIGHT - 1) + rssi) / RSSI_NOISE_WEIGHT;
      }
      if (burst->count && rssi > noise_floor + RSSI_NOISE_MARGIN_DB)
        burst->last_activity = now;
      update_progress(burst,
                      burst->count ? SUBGHZ_RX_PHASE_CAPTURING : SUBGHZ_RX_PHASE_WAITING,
                      now,
                      true,
                      rssi);
      last_rssi = now;
    }
    if (s_rx_mode == SUBGHZ_MODE_RAW) {
      err = atomic_load(&s_raw_rx.error);
      if (err != ESP_OK) {
        ESP_LOGE(TAG, "RAW stream overflow or DMA failure; capture discarded");
        break;
      }
      if (s_finish_requested && !raw_finished) {
        atomic_store(&s_raw_rx.stopping, true);
        // Allow a quiet-boundary callback to deliver the DMA tail before stopping.
        vTaskDelay(pdMS_TO_TICKS(RAW_FINISH_WAIT_MS));
        err = rmt_disable(s_rx_channel);
        if (err != ESP_OK)
          break;
        is_channel_enabled = false;
        raw_finished = true;
      }
      unsigned tail = atomic_load(&s_raw_rx.tail);
      if (tail != atomic_load(&s_raw_rx.head)) {
        size_t slot = tail % RAW_RING_BLOCKS;
        size_t count = decode_rmt_symbols(s_raw_rx.symbols + slot * RAW_RX_BUFFER_SIZE,
                                          s_raw_rx.counts[slot],
                                          decode_buffer,
                                          BURST_MAX_PULSES);
        if (count && !raw_file)
          err = subghz_raw_file_create(s_rx_freq, &s_rx_radio, &raw_file);
        if (err == ESP_OK && count)
          err = subghz_raw_file_append(raw_file, decode_buffer, count);
        atomic_store(&s_raw_rx.tail, tail + 1);
        if (err != ESP_OK)
          break;
        if (!burst->count && count)
          burst->started = now;
        burst->count += count > UINT32_MAX - burst->count ? UINT32_MAX - burst->count : count;
        if (burst->frames < UINT32_MAX)
          ++burst->frames;
        update_progress(burst, SUBGHZ_RX_PHASE_CAPTURING, now, false, 0);
        continue;
      }
      if (raw_finished) {
        if (!raw_file)
          break;
        err = atomic_load(&s_raw_rx.error);
        if (err == ESP_OK)
          err = subghz_raw_file_finish(raw_file);
        if (err != ESP_OK)
          break;
        xSemaphoreTake(s_result_mutex, portMAX_DELAY);
        if (!s_discard_capture) {
          s_raw_capture = raw_file;
          raw_file = NULL;
        }
        xSemaphoreGive(s_result_mutex);
        update_progress(burst, SUBGHZ_RX_PHASE_COMPLETE, now, false, 0);
        if (!raw_file) {
          publish_rx_result(false, NULL, NULL, "RAW", 0);
          ESP_LOGI(TAG, "RAW capture ready for Save");
          led_signal_info();
        }
        break;
      }
    }
    if (s_rx_mode != SUBGHZ_MODE_RAW && (err = read_capture_error()) != ESP_OK)
      break;
    if (s_rx_mode != SUBGHZ_MODE_RAW && s_finish_requested && !burst->count && !has_read_block &&
        subghz_capture_queued(s_read_rx.capture) == 0)
      break;
    if (s_rx_mode != SUBGHZ_MODE_RAW && burst->count &&
        (s_finish_requested || burst->is_limited ||
         now - burst->started >= pdMS_TO_TICKS(BURST_MAX_MS) ||
         (!has_read_block && subghz_capture_queued(s_read_rx.capture) == 0 &&
          now - burst->last_activity >= pdMS_TO_TICKS(BURST_QUIET_MS)))) {
      bool time_limited = now - burst->started >= pdMS_TO_TICKS(BURST_MAX_MS);
      bool keep_overlap = burst->is_limited && !time_limited && !s_finish_requested &&
                          burst->frames < BURST_MAX_FRAMES;
      burst->is_limited |= time_limited;
      update_progress(burst, SUBGHZ_RX_PHASE_ANALYZING, now, false, 0);
      bool accepted = s_state == SUBGHZ_RX_RUNNING && handle_scan_mode(burst);
      err = read_capture_error();
      if (err != ESP_OK || s_state != SUBGHZ_RX_RUNNING || subghz_receiver_get_error() != ESP_OK)
        break;
      subghz_rx_history_status_t history;
      if (accepted)
        update_progress(burst, SUBGHZ_RX_PHASE_COMPLETE, now, false, 0);
      if (accepted && (s_rx_mode != SUBGHZ_MODE_READ || !subghz_receiver_history_status(&history) ||
                       history.is_full))
        break;
      if (s_finish_requested)
        break;
      if (keep_overlap) {
        retain_burst_overlap(burst);
        if (!accepted && burst->rejected_bursts < UINT32_MAX)
          ++burst->rejected_bursts;
      } else {
        uint32_t rejected = burst->rejected_bursts;
        reset_noise_burst(burst);
        if (accepted)
          burst->rejected_bursts = rejected;
      }
      now = xTaskGetTickCount();
      last_hop_time = last_rssi = now;
      has_noise_floor = is_signal_hold = false;
      update_progress(
          burst, burst->count ? SUBGHZ_RX_PHASE_CAPTURING : SUBGHZ_RX_PHASE_WAITING, now, false, 0);
      continue;
    }
    if (!burst->count && s_is_hopping_active && uxQueueMessagesWaiting(s_rx_queue) == 0 &&
        (s_rx_mode != SUBGHZ_MODE_RAW ||
         atomic_load(&s_raw_rx.head) == atomic_load(&s_raw_rx.tail)) &&
        (s_rx_mode == SUBGHZ_MODE_RAW ||
         (!has_read_block && subghz_capture_queued(s_read_rx.capture) == 0)) &&
        now - last_hop_time >= hop_interval &&
        (!is_signal_hold || now - hold_started >= pdMS_TO_TICKS(HOP_SIGNAL_HOLD_MS))) {
      atomic_store(&s_raw_rx.stopping, true);
      atomic_store(&s_read_rx.stopping, true);
      err = rmt_disable(s_rx_channel);
      if (err != ESP_OK)
        break;
      is_channel_enabled = false;
      while (xQueueReceive(s_rx_queue, &rx_data, 0) == pdPASS) {}
      if (s_rx_mode != SUBGHZ_MODE_RAW) {
        subghz_capture_reset_quiescent(s_read_rx.capture);
        has_previous_read = false;
      }
      bool has_raw_data = s_rx_mode == SUBGHZ_MODE_RAW &&
                          atomic_load(&s_raw_rx.tail) != atomic_load(&s_raw_rx.head);
      if (!has_raw_data)
        err = handle_frequency_hopping(&last_hop_time);
      has_noise_floor = false;
      is_signal_hold = false;
      last_rssi = xTaskGetTickCount();
      if (err != ESP_OK)
        break;
      if (s_state != SUBGHZ_RX_RUNNING)
        break;
      err = rmt_enable(s_rx_channel);
      if (err != ESP_OK)
        break;
      is_channel_enabled = true;
      atomic_store(&s_raw_rx.stopping, false);
      atomic_store(&s_read_rx.stopping, false);
      err = arm_read_capture(s_rx_channel, raw_symbols, raw_symbols_size, &receive_config);
      if (err != ESP_OK)
        break;
    }

    if (s_rx_mode == SUBGHZ_MODE_RAW) {
      vTaskDelay(1);
      continue;
    }
    if (!has_read_block) {
      has_read_block = subghz_capture_acquire(s_read_rx.capture, &read_block);
      if (!has_read_block) {
        (void)xQueueReceive(s_rx_queue, &rx_data, pdMS_TO_TICKS(RX_QUEUE_TIMEOUT_MS));
        continue;
      }
    }
    if (s_state != SUBGHZ_RX_RUNNING)
      break;

    if (has_previous_read && read_block.event_sequence != previous_read.event_sequence + 1) {
      err = ESP_ERR_INVALID_RESPONSE;
      break;
    }
    size_t filtered_count = 0;
    for (size_t i = 0; i < read_block.count; ++i) {
      filtered_count += read_block.symbols[i].duration0 >= SOFTWARE_FILTER_US;
      filtered_count += read_block.symbols[i].duration1 >= SOFTWARE_FILTER_US;
    }
    // Keep an oversized next block acquired and immutable through analysis; never truncate it.
    if (filtered_count > BURST_MAX_PULSES - burst->count || burst->frames == BURST_MAX_FRAMES) {
      burst->is_limited = true;
      continue;
    }
    size_t offset = burst->count;
    size_t decode_idx = decode_rmt_symbols(
        read_block.symbols, read_block.count, decode_buffer + offset, BURST_MAX_PULSES - offset);
    if (decode_idx &&
        (s_rx_mode == SUBGHZ_MODE_RAW || burst->count || decode_idx >= BURST_MIN_PULSES)) {
      now = xTaskGetTickCount();
      if (!burst->count)
        burst->started = now;
      burst->count += decode_idx;
      burst->segment_starts[burst->frames] = burst->frames == 0 || !has_previous_read ||
                                             previous_read.is_last ||
                                             previous_read.arm_sequence != read_block.arm_sequence;
      burst->ends[burst->frames++] = burst->count;
      burst->last_activity = now;
      // A full DMA block can end mid-frame; keep collecting subsequent repetitions.
      burst->is_limited = burst->count == BURST_MAX_PULSES || burst->frames == BURST_MAX_FRAMES;
      update_progress(burst, SUBGHZ_RX_PHASE_CAPTURING, now, false, 0);
    }
    previous_read = read_block;
    has_previous_read = true;
    subghz_capture_release(s_read_rx.capture);
    has_read_block = false;
  }

cleanup:
  atomic_store(&s_raw_rx.stopping, true);
  atomic_store(&s_read_rx.stopping, true);
  s_state = SUBGHZ_RX_STOPPING;
  record_failure(err);
  while (s_rx_channel != NULL) {
    err = is_channel_enabled ? rmt_disable(s_rx_channel) : ESP_OK;
    if (err == ESP_OK) {
      is_channel_enabled = false;
      err = rmt_del_channel(s_rx_channel);
      if (err == ESP_OK) {
        s_rx_channel = NULL;
        break;
      }
    }
    record_failure(err);
    ESP_LOGD(TAG, "RMT cleanup pending: %s", esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(CLEANUP_RETRY_MS));
  }
  while (has_radio_config && (err = cc1101_set_preset(CC1101_PRESET_IDLE, 0)) != ESP_OK) {
    record_failure(err);
    vTaskDelay(pdMS_TO_TICKS(CLEANUP_RETRY_MS));
  }
  if (s_rx_mode != SUBGHZ_MODE_RAW) {
    if (has_read_block)
      subghz_capture_release(s_read_rx.capture);
    ESP_LOGI(TAG,
             "Read ring high-water=%u/%u max-decode=%llu us",
             atomic_load(&s_read_rx.high_water),
             READ_RING_BLOCKS,
             (unsigned long long)s_read_rx.max_decode_us);
    subghz_capture_destroy(s_read_rx.capture);
    s_read_rx.capture = NULL;
  }
  free(s_raw_rx.symbols);
  s_raw_rx.symbols = NULL;
  subghz_raw_file_release(raw_file);
  if (raw_symbols != NULL) {
    free(raw_symbols);
  }
  if (burst != NULL) {
    free(burst);
  }
  if (s_rx_queue != NULL) {
    vQueueDelete(s_rx_queue);
    s_rx_queue = NULL;
  }
  resource_release(s_rx_res); // covers a self-exit that never went through _stop
  s_rx_res = RES_HANDLE_NONE;
  s_state = SUBGHZ_RX_IDLE;
  vTaskDelete(NULL);
}

esp_err_t subghz_receiver_start(subghz_mode_t mode, cc1101_preset_t preset, uint32_t freq) {
  cc1101_radio_config_t config;
  esp_err_t error = cc1101_config_from_preset(preset, &config);
  return error == ESP_OK ? subghz_receiver_start_configured(mode, &config, freq) : error;
}

static esp_err_t start_with_raw_options(subghz_mode_t mode,
                                        const cc1101_radio_config_t *config,
                                        uint32_t freq,
                                        bool preview,
                                        int16_t threshold) {
  if (cc1101_config_validate(config) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  cc1101_preset_t preset = config->preset;
  if (mode < SUBGHZ_MODE_SCAN || mode >= SUBGHZ_MODE_COUNT || preset <= CC1101_PRESET_IDLE ||
      preset >= CC1101_PRESET_COUNT ||
      (freq != 0 && cc1101_rf_path_for_frequency(freq) == CC1101_RF_PATH_NONE))
    return ESP_ERR_INVALID_ARG;
  unsigned int expected = SUBGHZ_RX_IDLE;
  if (!atomic_compare_exchange_strong(&s_state, &expected, SUBGHZ_RX_RUNNING)) {
    return ESP_ERR_INVALID_STATE;
  }

  atomic_store(&s_error, ESP_OK);
  subghz_tx_stop();

  res_request_t res_req = {.id = RES_SUBGHZ,
                           .lane = RES_LANE_MAIN,
                           .owner_kind = RES_OWNER_UI,
                           .owner_task = NULL,
                           .allow_preempt = false};
  if (resource_acquire(&res_req, &s_rx_res) != ESP_OK) {
    ESP_LOGW(TAG, "SubGhz radio busy; RX not started");
    s_state = SUBGHZ_RX_IDLE;
    return ESP_ERR_INVALID_STATE;
  }

  s_finish_requested = false;
  s_rx_mode = mode;
  atomic_store(&s_raw_recording, mode == SUBGHZ_MODE_RAW && !preview);
  atomic_store(&s_raw_threshold, threshold);
  s_rx_preset = preset;
  s_rx_radio = *config;

  if (s_result_mutex == NULL)
    s_result_mutex = xSemaphoreCreateMutex();
  if (s_result_mutex == NULL) {
    ESP_LOGE(TAG, "Failed to allocate RX result mutex");
    resource_release(s_rx_res);
    s_rx_res = RES_HANDLE_NONE;
    s_state = SUBGHZ_RX_IDLE;
    return ESP_ERR_NO_MEM;
  }
  if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE) {
    resource_release(s_rx_res);
    s_rx_res = RES_HANDLE_NONE;
    s_state = SUBGHZ_RX_IDLE;
    return ESP_ERR_TIMEOUT;
  }
  if (mode != SUBGHZ_MODE_READ)
    clear_history();
  if (mode == SUBGHZ_MODE_READ && s_history == NULL) {
    s_history = heap_caps_malloc(sizeof(*s_history) * SUBGHZ_RX_HISTORY_CAPACITY,
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_history == NULL) {
      ESP_LOGE(TAG, "Cannot allocate read history");
      xSemaphoreGive(s_result_mutex);
      resource_release(s_rx_res);
      s_rx_res = RES_HANDLE_NONE;
      s_state = SUBGHZ_RX_IDLE;
      return ESP_ERR_NO_MEM;
    }
    memset(s_history, 0, sizeof(*s_history) * SUBGHZ_RX_HISTORY_CAPACITY);
  }
  if (s_history_status.is_full) {
    xSemaphoreGive(s_result_mutex);
    resource_release(s_rx_res);
    s_rx_res = RES_HANDLE_NONE;
    s_state = SUBGHZ_RX_IDLE;
    return ESP_ERR_INVALID_SIZE;
  }
  subghz_raw_file_release(s_raw_capture);
  s_raw_capture = NULL;
  free(s_capture_text);
  s_capture_text = NULL;
  s_capture_length = 0;
  s_discard_capture = false;
  memset(&s_latest, 0, sizeof(s_latest));
  memset(&s_progress, 0, sizeof(s_progress));
  xSemaphoreGive(s_result_mutex);

  if (freq == 0) {
    s_is_hopping_active = true;
    s_hop_idx = 0;
    s_rx_freq = HOP_FREQUENCIES[0];
  } else {
    s_is_hopping_active = false;
    s_rx_freq = freq;
  }

  BaseType_t ret = xTaskCreatePinnedToCore(
      subghz_rx_task, "subghz_rx", RX_TASK_STACK_SIZE, NULL, RX_TASK_PRIORITY, NULL, RX_TASK_CORE);
  if (ret != pdPASS) {
    ESP_LOGE(TAG, "Failed to create RX task");
    resource_release(s_rx_res);
    s_rx_res = RES_HANDLE_NONE;
    s_state = SUBGHZ_RX_IDLE;
    return ESP_ERR_NO_MEM;
  }

  return ESP_OK;
}

esp_err_t subghz_receiver_start_configured(subghz_mode_t mode,
                                           const cc1101_radio_config_t *config,
                                           uint32_t freq) {
  return start_with_raw_options(mode, config, freq, false, SUBGHZ_RAW_RSSI_OFF);
}

esp_err_t subghz_receiver_start_raw(const cc1101_radio_config_t *config,
                                    uint32_t freq,
                                    int16_t threshold_dbm) {
  if (!freq || !raw_threshold_valid(threshold_dbm))
    return ESP_ERR_INVALID_ARG;
  return start_with_raw_options(SUBGHZ_MODE_RAW, config, freq, true, threshold_dbm);
}

esp_err_t subghz_receiver_raw_record(void) {
  if (s_state != SUBGHZ_RX_RUNNING || s_rx_mode != SUBGHZ_MODE_RAW || s_finish_requested)
    return ESP_ERR_INVALID_STATE;
  atomic_store(&s_raw_recording, true);
  return ESP_OK;
}

esp_err_t subghz_receiver_raw_set_threshold(int16_t threshold_dbm) {
  if (!raw_threshold_valid(threshold_dbm))
    return ESP_ERR_INVALID_ARG;
  if (s_state != SUBGHZ_RX_RUNNING || s_rx_mode != SUBGHZ_MODE_RAW || s_finish_requested)
    return ESP_ERR_INVALID_STATE;
  atomic_store(&s_raw_threshold, threshold_dbm);
  return ESP_OK;
}

void subghz_receiver_finish(void) {
  subghz_rx_progress_t progress;
  if (subghz_receiver_get_progress(&progress) &&
      (progress.pulse_count || s_rx_mode == SUBGHZ_MODE_RAW || s_rx_mode == SUBGHZ_MODE_READ) &&
      s_state == SUBGHZ_RX_RUNNING)
    s_finish_requested = true;
}

void subghz_receiver_stop(void) {
  unsigned int expected = SUBGHZ_RX_RUNNING;
  atomic_compare_exchange_strong(&s_state, &expected, SUBGHZ_RX_STOPPING);
}

esp_err_t subghz_receiver_get_error(void) {
  return atomic_load(&s_error);
}

bool subghz_receiver_is_running(void) {
  return s_state != SUBGHZ_RX_IDLE;
}

bool subghz_receiver_get_result(subghz_rx_result_t *out) {
  if (out == NULL || s_result_mutex == NULL)
    return false;
  if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return false;

  bool has = (s_latest.seq != 0);
  if (has) {
    *out = s_latest;
    out->data.protocol_name = out->name_buf;
  }
  xSemaphoreGive(s_result_mutex);
  return has;
}

void subghz_receiver_discard(void) {
  if (s_result_mutex == NULL)
    return;
  xSemaphoreTake(s_result_mutex, portMAX_DELAY);
  s_discard_capture = true;
  clear_history();
  subghz_raw_file_release(s_raw_capture);
  s_raw_capture = NULL;
  free(s_capture_text);
  s_capture_text = NULL;
  s_capture_length = 0;
  s_latest.seq = 0;
  xSemaphoreGive(s_result_mutex);
}

esp_err_t subghz_receiver_copy_capture(uint32_t sequence, char **out_text) {
  if (out_text == NULL || s_result_mutex == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_text = NULL;
  xSemaphoreTake(s_result_mutex, portMAX_DELAY);
  esp_err_t error = ESP_ERR_INVALID_STATE;
  const char *text = sequence != 0 && sequence == s_latest.seq ? s_capture_text : NULL;
  size_t length = s_capture_length;
  for (uint32_t i = 0; i < s_history_status.count; ++i) {
    if (sequence != 0 && s_history[i].entry.result.seq == sequence) {
      text = s_history[i].text;
      length = s_history[i].length;
      break;
    }
  }
  if (text != NULL) {
    *out_text = heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (*out_text != NULL) {
      memcpy(*out_text, text, length + 1);
      error = ESP_OK;
    } else {
      ESP_LOGE(TAG, "Cannot copy pending capture");
      error = ESP_ERR_NO_MEM;
    }
  }
  xSemaphoreGive(s_result_mutex);
  return error;
}

static void mark_saved(uint32_t sequence, const char *name) {
  if (s_result_mutex != NULL) {
    xSemaphoreTake(s_result_mutex, portMAX_DELAY);
    for (uint32_t i = 0; i < s_history_status.count; ++i) {
      if (s_history[i].entry.result.seq != sequence)
        continue;
      s_history[i].entry.is_saved = true;
      strlcpy(
          s_history[i].entry.result.save_name, name, sizeof(s_history[i].entry.result.save_name));
      ++s_history_status.revision;
      break;
    }
    xSemaphoreGive(s_result_mutex);
  }
}

esp_err_t subghz_receiver_save(uint32_t sequence, const char *name) {
  subghz_raw_file_t *raw_file = NULL;
  if (subghz_receiver_acquire_raw(sequence, &raw_file) == ESP_OK) {
    esp_err_t error = subghz_raw_file_save(raw_file, name);
    subghz_raw_file_release(raw_file);
    return error;
  }
  char *text = NULL;
  esp_err_t error = subghz_receiver_copy_capture(sequence, &text);
  if (error == ESP_OK)
    error = subghz_storage_save_capture(name, text);
  free(text);
  if (error == ESP_OK)
    mark_saved(sequence, name);
  return error;
}

static void save_task(void *argument) {
  char *text = argument;
  esp_err_t error = subghz_storage_save_capture(s_save_name, text);
  free(text);
  if (error == ESP_OK)
    mark_saved(s_save_sequence, s_save_name);
  xSemaphoreTake(s_result_mutex, portMAX_DELAY);
  s_save_error = error;
  s_is_saving = false;
  xSemaphoreGive(s_result_mutex);
  vTaskDelete(NULL);
}

esp_err_t subghz_receiver_save_async(uint32_t sequence, const char *name) {
  if (name == NULL || name[0] == '\0' || strlen(name) >= sizeof(s_save_name) ||
      s_result_mutex == NULL)
    return ESP_ERR_INVALID_ARG;
  xSemaphoreTake(s_result_mutex, portMAX_DELAY);
  if (s_is_saving) {
    xSemaphoreGive(s_result_mutex);
    return ESP_ERR_INVALID_STATE;
  }
  s_is_saving = true;
  s_save_sequence = sequence;
  strlcpy(s_save_name, name, sizeof(s_save_name));
  xSemaphoreGive(s_result_mutex);
  char *text = NULL;
  esp_err_t error = subghz_receiver_copy_capture(sequence, &text);
  if (error == ESP_OK && xTaskCreatePinnedToCore(save_task,
                                                 "subghz_save",
                                                 SAVE_TASK_STACK_SIZE,
                                                 text,
                                                 SYS_PRIO_SERVICE_LO,
                                                 NULL,
                                                 SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot start capture save worker");
    error = ESP_ERR_NO_MEM;
  }
  if (error != ESP_OK) {
    free(text);
    xSemaphoreTake(s_result_mutex, portMAX_DELAY);
    s_save_error = error;
    s_is_saving = false;
    xSemaphoreGive(s_result_mutex);
  }
  return error;
}

bool subghz_receiver_save_complete(uint32_t sequence, esp_err_t *out_error) {
  if (out_error == NULL || s_result_mutex == NULL ||
      xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(RESULT_LOCK_TIMEOUT_MS)) != pdTRUE)
    return false;
  bool is_complete = sequence != 0 && sequence == s_save_sequence && !s_is_saving;
  if (is_complete)
    *out_error = s_save_error;
  xSemaphoreGive(s_result_mutex);
  return is_complete;
}

esp_err_t subghz_receiver_acquire_raw(uint32_t sequence, subghz_raw_file_t **out_file) {
  if (!out_file || !s_result_mutex)
    return ESP_ERR_INVALID_ARG;
  *out_file = NULL;
  xSemaphoreTake(s_result_mutex, portMAX_DELAY);
  if (sequence && sequence == s_latest.seq && s_raw_capture) {
    subghz_raw_file_acquire(s_raw_capture);
    *out_file = s_raw_capture;
  }
  xSemaphoreGive(s_result_mutex);
  return *out_file ? ESP_OK : ESP_ERR_NOT_FOUND;
}
