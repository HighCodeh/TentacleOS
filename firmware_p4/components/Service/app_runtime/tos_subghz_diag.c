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

#include "tos_subghz_diag.h"
#include "tos_api_subghz.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cc1101.h"
#include "cc1101_lease.h"
#include "pin_def.h"
#include "tos_app_ctx.h"
#include "host_link_local_rf.h"

static const char *TAG = "SUBGHZ_DIAG";
#define DIAG_STAGING_SLOTS    TOS_SUBGHZ_DIAG_STAGING_SLOTS
#define DIAG_SYMBOLS          512U
#define DIAG_FILTER_US        15U
#define DIAG_STATUS_READ      0x40U
#define DIAG_STATUS_PERIOD_US 100000U
#define DIAG_MIN_MS           100U
#define DIAG_MIN_SLOTS        8U

typedef struct {
  tos_subghz_diag_record_t record;
  int32_t raw[TOS_SUBGHZ_DIAG_MAX_PULSES];
} tos_subghz_diag_slot_t;
typedef struct {
  rmt_symbol_word_t symbols[DIAG_SYMBOLS];
  uint64_t callback_us;
  uint32_t event_sequence;
  uint32_t arm_sequence;
  uint32_t count;
  bool is_last;
  bool used;
} tos_subghz_diag_stage_t;
static portMUX_TYPE s_diag_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_active;
static atomic_int s_fatal;
static struct {
  tos_subghz_diag_slot_t *slots;
  tos_subghz_diag_stage_t *stages;
  TaskHandle_t owner;
  tos_subghz_diag_config_t config;
  tos_subghz_diag_status_t status;
  uint32_t head, tail, arm_sequence;
  uint32_t readers;
  uint64_t last_status_us;
  bool stopped;
  bool path_restore_needed;
  tos_subghz_diag_slot_t *writing;
} s_diag;

static void flush_staged(void);

static void reclaim_detached(void) {
  tos_subghz_diag_slot_t *slots = NULL;
  tos_subghz_diag_stage_t *stages = NULL;
  portENTER_CRITICAL(&s_diag_lock);
  if (s_diag.owner == NULL && s_diag.stopped && s_diag.readers == 0) {
    slots = s_diag.slots;
    stages = s_diag.stages;
    s_diag.slots = NULL;
    s_diag.stages = NULL;
  }
  portEXIT_CRITICAL(&s_diag_lock);
  free(slots);
  free(stages);
}

bool tos_subghz_diag_allocated(void) {
  portENTER_CRITICAL(&s_diag_lock);
  bool allocated = s_diag.slots != NULL;
  portEXIT_CRITICAL(&s_diag_lock);
  return allocated;
}
bool tos_subghz_diag_active(void) {
  return atomic_load(&s_active);
}
bool tos_subghz_diag_partial(void) {
  return tos_subghz_diag_active() && s_diag.config.mode == TOS_SUBGHZ_DIAG_PARTIAL;
}
esp_err_t tos_subghz_diag_prepare(const tos_subghz_diag_config_t *config,
                                  uint32_t session,
                                  TaskHandle_t owner) {
  if (config == NULL || owner == NULL || config->slots < DIAG_MIN_SLOTS ||
      config->slots > TOS_SUBGHZ_DIAG_MAX_SLOTS || config->duration_ms < DIAG_MIN_MS ||
      config->duration_ms > TOS_SUBGHZ_DIAG_MAX_MS || config->mode > TOS_SUBGHZ_DIAG_PARTIAL ||
      config->rf_path > 4 || config->reserved[0] || config->reserved[1] || config->reserved[2])
    return ESP_ERR_INVALID_ARG;
  if (tos_subghz_diag_allocated())
    return ESP_ERR_INVALID_STATE;
  tos_subghz_diag_slot_t *slots =
      heap_caps_calloc(config->slots, sizeof(*slots), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  // Reusable DMA halves must be copied before ISR return. Only this bounded staging is internal.
  tos_subghz_diag_stage_t *stages =
      heap_caps_calloc(DIAG_STAGING_SLOTS, sizeof(*stages), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (slots == NULL || stages == NULL) {
    ESP_LOGE(TAG, "Cannot allocate bounded diagnostic buffers");
    free(slots);
    free(stages);
    return ESP_ERR_NO_MEM;
  }
  portENTER_CRITICAL(&s_diag_lock);
  memset(&s_diag, 0, sizeof(s_diag));
  s_diag.slots = slots;
  s_diag.stages = stages;
  s_diag.owner = owner;
  s_diag.config = *config;
  s_diag.status.version = TOS_SUBGHZ_DIAG_VERSION;
  s_diag.status.session = session;
  s_diag.status.mode = config->mode;
  s_diag.status.requested_rf_path = config->rf_path;
  s_diag.status.path_restored = config->rf_path == 0;
  s_diag.status.phase = 1;
  portEXIT_CRITICAL(&s_diag_lock);
  atomic_store(&s_fatal, ESP_OK);
  atomic_store(&s_active, true);
  return ESP_OK;
}
void tos_subghz_diag_detach(TaskHandle_t owner) {
  portENTER_CRITICAL(&s_diag_lock);
  if (s_diag.owner == owner)
    s_diag.owner = NULL;
  portEXIT_CRITICAL(&s_diag_lock);
  reclaim_detached();
}
esp_err_t tos_subghz_diag_dispose(uint32_t session) {
  portENTER_CRITICAL(&s_diag_lock);
  bool allowed = s_diag.slots != NULL && s_diag.status.session == session &&
                 s_diag.owner == xTaskGetCurrentTaskHandle() && s_diag.stopped;
  if (allowed)
    s_diag.owner = NULL;
  portEXIT_CRITICAL(&s_diag_lock);
  if (!allowed)
    return ESP_ERR_INVALID_STATE;
  reclaim_detached();
  return ESP_OK;
}
void tos_subghz_diag_phase(uint32_t phase, esp_err_t error) {
  if (!tos_subghz_diag_allocated())
    return;
  if (phase == TOS_SUBGHZ_DIAG_IDLE && !s_diag.stopped)
    flush_staged();
  portENTER_CRITICAL(&s_diag_lock);
  s_diag.status.phase = phase;
  if (error != ESP_OK)
    s_diag.status.terminal_error = error;
  if (phase == TOS_SUBGHZ_DIAG_IDLE && atomic_load(&s_fatal) != ESP_OK)
    s_diag.status.terminal_error = atomic_load(&s_fatal);
  if (phase == TOS_SUBGHZ_DIAG_IDLE && !s_diag.stopped) {
    s_diag.stopped = true;
    s_diag.status.stopped_us = esp_timer_get_time();
    atomic_store(&s_active, false);
  }
  portEXIT_CRITICAL(&s_diag_lock);
  if (phase == TOS_SUBGHZ_DIAG_IDLE)
    reclaim_detached();
}
bool tos_subghz_diag_should_stop(void) {
  if (!tos_subghz_diag_active())
    return false;
  return atomic_load(&s_fatal) != ESP_OK ||
         (s_diag.status.deadline_us != 0 &&
          (uint64_t)esp_timer_get_time() >= s_diag.status.deadline_us);
}
esp_err_t tos_subghz_diag_error(void) {
  return atomic_load(&s_fatal);
}

static tos_subghz_diag_slot_t *reserve_slot(uint32_t kind) {
  portENTER_CRITICAL(&s_diag_lock);
  if (s_diag.head - s_diag.tail >= s_diag.config.slots) {
    ++s_diag.status.ring_drops;
    portEXIT_CRITICAL(&s_diag_lock);
    atomic_store(&s_fatal, ESP_ERR_NO_MEM);
    return NULL;
  }
  uint32_t index = s_diag.head % s_diag.config.slots;
  uint32_t sequence = s_diag.head + 1U;
  portEXIT_CRITICAL(&s_diag_lock);
  tos_subghz_diag_slot_t *slot = &s_diag.slots[index];
  memset(&slot->record, 0, sizeof(slot->record));
  slot->record.version = TOS_SUBGHZ_DIAG_VERSION;
  slot->record.session = s_diag.status.session;
  slot->record.record_sequence = sequence;
  slot->record.kind = kind;
  s_diag.writing = slot;
  return slot;
}
static void publish_slot(void) {
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.head;
  s_diag.status.queued = s_diag.head - s_diag.tail;
  if (s_diag.status.queued > s_diag.status.ring_high_water)
    s_diag.status.ring_high_water = s_diag.status.queued;
  portEXIT_CRITICAL(&s_diag_lock);
  s_diag.writing = NULL;
}
static esp_err_t sample_status(tos_subghz_diag_record_t *record) {
  record->status_sample_us = esp_timer_get_time();
  esp_err_t error = cc1101_get_register(CC1101_RSSI | DIAG_STATUS_READ, &record->rssi_raw);
  if (error == ESP_OK)
    error = cc1101_get_register(CC1101_MARCSTATE | DIAG_STATUS_READ, &record->marcstate);
  if (error == ESP_OK)
    error = cc1101_get_register(CC1101_PKTSTATUS | DIAG_STATUS_READ, &record->pktstatus);
  if (error == ESP_OK)
    error = cc1101_get_register(CC1101_FREQEST | DIAG_STATUS_READ, &record->freqest);
  record->status_error = error;
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.status.status_samples;
  portEXIT_CRITICAL(&s_diag_lock);
  s_diag.last_status_us = record->status_sample_us;
  if (error != ESP_OK)
    atomic_store(&s_fatal, error);
  return error;
}
esp_err_t tos_subghz_diag_readback(void) {
  if (!tos_subghz_diag_active())
    return ESP_OK;
  if (s_diag.config.rf_path != 0) {
    s_diag.path_restore_needed = true;
    esp_err_t path_error = cc1101_diag_select_rf_path(s_diag.config.rf_path);
    if (path_error == ESP_OK) {
      path_error = cc1101_enter_rx_mode();
      if (path_error == ESP_OK)
        path_error = cc1101_lease_take_error();
    }
    if (path_error != ESP_OK) {
      atomic_store(&s_fatal, path_error);
      return path_error;
    }
  }
  uint8_t regs[TOS_SUBGHZ_DIAG_REG_COUNT] = {0};
  uint8_t pa[TOS_SUBGHZ_DIAG_PA_COUNT] = {0};
  uint64_t timestamp = esp_timer_get_time();
  esp_err_t error = ESP_OK;
  for (uint8_t i = 0; i < TOS_SUBGHZ_DIAG_REG_COUNT && error == ESP_OK; ++i)
    error = cc1101_get_register(i, &regs[i]);
  if (error == ESP_OK) {
    cc1101_read_burst(CC1101_PATABLE, pa, sizeof(pa));
    error = cc1101_lease_take_error();
  }
  portENTER_CRITICAL(&s_diag_lock);
  memcpy(s_diag.status.registers, regs, sizeof(regs));
  memcpy(s_diag.status.patable, pa, sizeof(pa));
  s_diag.status.initial_readback_us = timestamp;
  s_diag.status.initial_readback_error = error;
  s_diag.status.rf_switch_v1 = gpio_get_level(GPIO_RF_SW_V1_PIN);
  s_diag.status.rf_switch_v2 = gpio_get_level(GPIO_RF_SW_V2_PIN);
  portEXIT_CRITICAL(&s_diag_lock);
  if (error != ESP_OK)
    atomic_store(&s_fatal, error);
  return error;
}
esp_err_t tos_subghz_diag_restore_path(void) {
  if (!tos_subghz_diag_active() || !s_diag.path_restore_needed)
    return ESP_OK;
  esp_err_t error = cc1101_diag_select_rf_path(0);
  if (error == ESP_OK) {
    s_diag.path_restore_needed = false;
    portENTER_CRITICAL(&s_diag_lock);
    s_diag.status.restored_rf_switch_v1 = gpio_get_level(GPIO_RF_SW_V1_PIN);
    s_diag.status.restored_rf_switch_v2 = gpio_get_level(GPIO_RF_SW_V2_PIN);
    s_diag.status.path_restored = true;
    portEXIT_CRITICAL(&s_diag_lock);
  }
  return error;
}
bool tos_subghz_diag_rx_done(const rmt_rx_done_event_data_t *event, QueueHandle_t queue) {
  BaseType_t wake = pdFALSE;
  uint64_t timestamp = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&s_diag_lock);
  uint32_t sequence = ++s_diag.status.callbacks;
  if (!event->flags.is_last)
    ++s_diag.status.partial_callbacks;
  if (event->num_symbols > DIAG_SYMBOLS ||
      (event->num_symbols != 0 && event->received_symbols == NULL)) {
    ++s_diag.status.staging_drops;
    portEXIT_CRITICAL_ISR(&s_diag_lock);
    atomic_store(&s_fatal, ESP_ERR_INVALID_SIZE);
    return false;
  }
  uint32_t index = DIAG_STAGING_SLOTS;
  for (uint32_t i = 0; i < DIAG_STAGING_SLOTS; ++i) {
    if (!s_diag.stages[i].used) {
      index = i;
      s_diag.stages[i].used = true;
      break;
    }
  }
  if (index == DIAG_STAGING_SLOTS) {
    ++s_diag.status.staging_drops;
    portEXIT_CRITICAL_ISR(&s_diag_lock);
    atomic_store(&s_fatal, ESP_ERR_NO_MEM);
    return false;
  }
  tos_subghz_diag_stage_t *stage = &s_diag.stages[index];
  stage->event_sequence = sequence;
  stage->callback_us = timestamp;
  stage->arm_sequence = s_diag.arm_sequence;
  stage->count = event->num_symbols;
  stage->is_last = event->flags.is_last;
  portEXIT_CRITICAL_ISR(&s_diag_lock);
  if (event->num_symbols != 0)
    memcpy(stage->symbols, event->received_symbols, event->num_symbols * sizeof(*stage->symbols));
  rmt_rx_done_event_data_t copy = *event;
  copy.received_symbols = stage->symbols;
  if (xQueueSendFromISR(queue, &copy, &wake) != pdTRUE) {
    portENTER_CRITICAL_ISR(&s_diag_lock);
    stage->used = false;
    ++s_diag.status.callback_queue_drops;
    portEXIT_CRITICAL_ISR(&s_diag_lock);
    atomic_store(&s_fatal, ESP_ERR_NO_MEM);
  }
  return wake == pdTRUE;
}
esp_err_t tos_subghz_diag_capture(const rmt_rx_done_event_data_t *event) {
  tos_subghz_diag_stage_t *stage = NULL;
  for (uint32_t i = 0; i < DIAG_STAGING_SLOTS; ++i)
    if (event->received_symbols == s_diag.stages[i].symbols && s_diag.stages[i].used)
      stage = &s_diag.stages[i];
  if (stage == NULL || event->num_symbols > DIAG_SYMBOLS)
    return ESP_ERR_INVALID_SIZE;
  tos_subghz_diag_slot_t *slot = reserve_slot(TOS_SUBGHZ_DIAG_CAPTURE);
  if (slot != NULL) {
    slot->record.callback_us = stage->callback_us;
    slot->record.worker_begin_us = esp_timer_get_time();
    slot->record.event_sequence = stage->event_sequence;
    slot->record.arm_sequence = stage->arm_sequence;
    slot->record.symbol_count = event->num_symbols;
    slot->record.flags = event->flags.is_last ? TOS_SUBGHZ_DIAG_LAST : 0;
    if (event->num_symbols == DIAG_SYMBOLS) {
      slot->record.flags |= TOS_SUBGHZ_DIAG_FULL;
      portENTER_CRITICAL(&s_diag_lock);
      ++s_diag.status.full_buffer_events;
      portEXIT_CRITICAL(&s_diag_lock);
    }
    if (event->num_symbols == 0) {
      portENTER_CRITICAL(&s_diag_lock);
      ++s_diag.status.zero_symbol_events;
      portEXIT_CRITICAL(&s_diag_lock);
    }
    for (size_t i = 0; i < event->num_symbols; ++i) {
      rmt_symbol_word_t symbol = stage->symbols[i];
      if (symbol.duration0)
        slot->raw[slot->record.raw_count++] =
            symbol.level0 ? (int32_t)symbol.duration0 : -(int32_t)symbol.duration0;
      if (symbol.duration1)
        slot->raw[slot->record.raw_count++] =
            symbol.level1 ? (int32_t)symbol.duration1 : -(int32_t)symbol.duration1;
    }
  }
  // Caller must finish converting the staging symbols before releasing it.
  return slot != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}
void tos_subghz_diag_arm_begin(void) {
  if (!tos_subghz_diag_active())
    return;
  uint64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.status.arms;
  ++s_diag.arm_sequence;
  if (s_diag.status.start_us == 0) {
    s_diag.status.start_us = now;
    s_diag.status.deadline_us = now + (uint64_t)s_diag.config.duration_ms * 1000U;
  }
  portEXIT_CRITICAL(&s_diag_lock);
  if (s_diag.writing != NULL)
    s_diag.writing->record.rearm_begin_us = now;
}
void tos_subghz_diag_arm_end(esp_err_t error) {
  if (!tos_subghz_diag_active())
    return;
  if (s_diag.writing != NULL)
    s_diag.writing->record.rearm_end_us = esp_timer_get_time();
  if (error != ESP_OK) {
    portENTER_CRITICAL(&s_diag_lock);
    ++s_diag.status.arm_failures;
    portEXIT_CRITICAL(&s_diag_lock);
    atomic_store(&s_fatal, error);
  }
}
void tos_subghz_diag_decode_begin(void) {
  if (tos_subghz_diag_active() && s_diag.writing != NULL) {
    (void)sample_status(&s_diag.writing->record);
    s_diag.writing->record.decode_begin_us = esp_timer_get_time();
  }
}
esp_err_t
tos_subghz_diag_capture_end(const tos_subghz_signal_t *signal, esp_err_t error, uint32_t filtered) {
  if (!tos_subghz_diag_active() || s_diag.writing == NULL)
    return error;
  tos_subghz_diag_record_t *record = &s_diag.writing->record;
  record->decode_end_us = esp_timer_get_time();
  record->signal = *signal;
  record->filtered_count = filtered;
  record->removed_short_count = record->raw_count - filtered;
  record->receive_error = error;
  if (tos_subghz_diag_partial())
    record->flags |= TOS_SUBGHZ_DIAG_DECODE_SKIPPED;
  esp_err_t status_error =
      record->status_sample_us == 0 ? sample_status(record) : record->status_error;
  publish_slot();
  return status_error != ESP_OK ? status_error : error;
}
esp_err_t tos_subghz_diag_wait_sample(void) {
  if (!tos_subghz_diag_active())
    return ESP_OK;
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.status.waits_without_event;
  portEXIT_CRITICAL(&s_diag_lock);
  if ((uint64_t)esp_timer_get_time() - s_diag.last_status_us < DIAG_STATUS_PERIOD_US)
    return ESP_OK;
  tos_subghz_diag_slot_t *slot = reserve_slot(TOS_SUBGHZ_DIAG_STATUS);
  if (slot == NULL)
    return ESP_ERR_NO_MEM;
  esp_err_t error = sample_status(&slot->record);
  publish_slot();
  return error;
}
void tos_subghz_diag_mailbox_overwrite(void) {
  if (!tos_subghz_diag_active())
    return;
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.status.latest_mailbox_overwrites;
  portEXIT_CRITICAL(&s_diag_lock);
}
void tos_subghz_diag_cleanup_result(esp_err_t error) {
  if (!tos_subghz_diag_active())
    return;
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.status.cleanups;
  s_diag.status.cleanup_error = error;
  if (error != ESP_OK)
    ++s_diag.status.cleanup_failures;
  portEXIT_CRITICAL(&s_diag_lock);
}
void tos_subghz_diag_stop_pending(bool pending) {
  if (!tos_subghz_diag_active())
    return;
  portENTER_CRITICAL(&s_diag_lock);
  s_diag.status.terminal_inflight_discarded = pending;
  portEXIT_CRITICAL(&s_diag_lock);
}
// Called once symbols were converted; the ISR may then reuse this internal slot.
void tos_subghz_diag_release_stage(const rmt_rx_done_event_data_t *event) {
  portENTER_CRITICAL(&s_diag_lock);
  for (uint32_t i = 0; i < DIAG_STAGING_SLOTS; ++i)
    if (event->received_symbols == s_diag.stages[i].symbols)
      s_diag.stages[i].used = false;
  portEXIT_CRITICAL(&s_diag_lock);
}
static void flush_staged(void) {
  // The RMT channel has been deleted: these callbacks cannot be overwritten now.
  for (;;) {
    tos_subghz_diag_stage_t *next = NULL;
    for (uint32_t i = 0; i < DIAG_STAGING_SLOTS; ++i)
      if (s_diag.stages[i].used &&
          (next == NULL || s_diag.stages[i].event_sequence < next->event_sequence))
        next = &s_diag.stages[i];
    if (next == NULL)
      break;
    rmt_rx_done_event_data_t event = {.received_symbols = next->symbols,
                                      .num_symbols = next->count,
                                      .flags.is_last = next->is_last};
    if (tos_subghz_diag_capture(&event) == ESP_OK) {
      tos_subghz_diag_record_t *record = &s_diag.writing->record;
      for (uint32_t i = 0; i < record->raw_count; ++i)
        if (s_diag.writing->raw[i] >= (int32_t)DIAG_FILTER_US ||
            s_diag.writing->raw[i] <= -(int32_t)DIAG_FILTER_US)
          ++record->filtered_count;
      record->removed_short_count = record->raw_count - record->filtered_count;
      record->flags |= TOS_SUBGHZ_DIAG_DECODE_SKIPPED;
      record->signal.freq_hz = s_diag.config.frequency_hz;
      publish_slot();
    }
    next->used = false;
  }
}
int tos_api_subghz_diag_read(uint32_t session,
                             tos_subghz_diag_record_t *record,
                             int32_t *raw,
                             int max) {
  if (record == NULL || raw == NULL || max <= 0 || max > (int)TOS_SUBGHZ_DIAG_MAX_PULSES)
    return -ESP_ERR_INVALID_ARG;
  if (!tos_app_cap_check(TOS_CAP_RADIO_RX))
    return -ESP_ERR_NOT_SUPPORTED;
  // The app manager takes this same lock before suspending/deleting an owner.
  // Try only: polling must never wait behind an RX operation.
  if (!host_local_rf_lock(0))
    return -ESP_ERR_TIMEOUT;
  portENTER_CRITICAL(&s_diag_lock);
  if (s_diag.slots == NULL || s_diag.status.session != session ||
      s_diag.owner != xTaskGetCurrentTaskHandle() || s_diag.readers != 0) {
    portEXIT_CRITICAL(&s_diag_lock);
    host_local_rf_unlock();
    return -ESP_ERR_INVALID_STATE;
  }
  if (s_diag.head == s_diag.tail) {
    portEXIT_CRITICAL(&s_diag_lock);
    host_local_rf_unlock();
    return 0;
  }
  tos_subghz_diag_slot_t *slot = &s_diag.slots[s_diag.tail % s_diag.config.slots];
  if (slot->record.raw_count > (uint32_t)max) {
    portEXIT_CRITICAL(&s_diag_lock);
    host_local_rf_unlock();
    return -ESP_ERR_INVALID_SIZE;
  }
  ++s_diag.readers;
  portEXIT_CRITICAL(&s_diag_lock);
  *record = slot->record;
  memcpy(raw, slot->raw, record->raw_count * sizeof(*raw));
  portENTER_CRITICAL(&s_diag_lock);
  ++s_diag.tail;
  ++s_diag.status.dequeued;
  s_diag.status.queued = s_diag.head - s_diag.tail;
  --s_diag.readers;
  portEXIT_CRITICAL(&s_diag_lock);
  reclaim_detached();
  host_local_rf_unlock();
  return 1;
}
esp_err_t tos_api_subghz_diag_status(uint32_t session, tos_subghz_diag_status_t *status) {
  if (status == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!tos_app_cap_check(TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  portENTER_CRITICAL(&s_diag_lock);
  bool allowed = s_diag.slots != NULL && s_diag.status.session == session &&
                 s_diag.owner == xTaskGetCurrentTaskHandle();
  if (allowed)
    *status = s_diag.status;
  portEXIT_CRITICAL(&s_diag_lock);
  if (!allowed)
    return ESP_ERR_INVALID_STATE;
  status->now_us = esp_timer_get_time();
  return ESP_OK;
}
