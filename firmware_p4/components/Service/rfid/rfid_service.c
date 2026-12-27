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

#include "rfid_service.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "led_control.h"
#include "lf_rfid.h"
#include "lf_rfid_rmt.h"
#include "power_manager.h"
#include "rf_frontend.h"
#include "rfid_config.h"
#include "rfid_program.h"
#include "sys_prio.h"
#include "sys_time.h"

#define WORKER_STACK_BYTES 6144U
#define POLL_MS            5U
#define CONFIG_TIMEOUT_MS  250U
#define CLEANUP_POLL_MS    100U
#define CLEANUP_RETRY_US   1000000U
#define RX_BATCH_PULSES    256U
#define FILE_SCAN_BATCH    64U
#define US_PER_MS          1000U
#define READ_MODE_US       2000000U
#define READ_DROP_MS       50U
#define READ_SETTLE_MS     450U
#define SENSE_PAIRS        64U
#define SENSE_FIFTHS       5U
#define PSK_CARRIER_HZ     62500U
#define PSK_DUTY_PERMILLE  250U
#define WRITE_SETTLE_MS    20U
#define DUTY_PERMILLE      1000U
#define TENTHS_PER_PERCENT 10U
#define SHORT_PULSE_US     128U
#define LONG_PULSE_US      512U
#define NAME_PREFIX_LENGTH 11U
#define NAME_VALUE_SIZE    24U
#define NAME_DATE_FORMAT   "%Y-%m-%d_%H,%M,%S"
#define NAME_DATE_LENGTH   19U

_Static_assert(RFID_SERVICE_MAX_MS *US_PER_MS / READ_MODE_US < UINT8_MAX,
               "Read phase counts must fit in a byte");

typedef struct {
  uint64_t time_us;
  uint32_t count;
  uint32_t min_us;
  uint32_t max_us;
} rfid_level_stats_t;

typedef struct {
  rfid_level_stats_t high;
  rfid_level_stats_t low;
  uint32_t short_count;
  uint32_t long_count;
} rfid_signal_stats_t;

typedef struct {
  uint64_t high_us;
  uint64_t total_us;
  uint32_t pending_high_us;
  uint8_t pairs;
  bool has_signal;
} rfid_read_sense_t;

static const char *TAG = "RFID_SERVICE";
static const char *const s_adjectives[] = {
    "amber", "blue",   "brave",  "bright", "calm",  "clear", "cool",  "coral",
    "deep",  "fast",   "gentle", "gold",   "green", "happy", "icy",   "kind",
    "light", "lucky",  "mellow", "misty",  "pale",  "proud", "quiet", "red",
    "round", "silver", "small",  "soft",   "sunny", "swift", "tiny",  "wild"};
static const char *const s_nouns[] = {
    "bay",   "bear", "bird", "breeze", "brook", "cape",  "cloud", "comet", "crab", "dawn", "dune",
    "eagle", "fern", "fish", "fox",    "frog",  "grove", "hill",  "lake",  "leaf", "moon", "oak",
    "owl",   "pine", "rain", "reef",   "river", "shell", "star",  "tide",  "wave", "wolf"};
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static rfid_service_snapshot_t s_results[RFID_CLIENT_COUNT];
static rfid_service_snapshot_t *s_active;
static bool s_is_creating;
static bool s_is_shutting_down;
static bool s_discard_result;
static rfid_service_request_t s_request;
static rfid_service_drive_t s_desired_drive;
static uint16_t s_next_adjustment_window;
static uint32_t s_next_ticket;
static bool s_is_cancelled;
static bool s_retry_cleanup;

static void worker(void *context);
static void activate_locked(uint32_t ticket);
static rfid_service_snapshot_t *find_locked(uint32_t ticket);
static esp_err_t stop_ticket(uint32_t ticket, bool discard);
static void update_locked(rfid_service_snapshot_t *value);
static void publish(rfid_service_snapshot_t *value);
static bool is_cancelled(void);
static bool scan_cancelled(uint32_t scanned);
static bool raw_cancelled(uint32_t chunks, const rfid_file_raw_progress_t *progress);
static esp_err_t validate_operation(const rfid_service_request_t *request);
static esp_err_t close_radio(void);
static bool encoding_cancelled(void *context);
static esp_err_t check_deadline(int64_t deadline);
static esp_err_t reader_delay(uint32_t delay_ms, int64_t deadline);
static esp_err_t start_reader(bool is_psk, int64_t deadline, uint32_t settle_ms);
static void record_event(rfid_service_read_activity_t *activity, rfid_service_read_event_t event);
static void begin_read_phase(rfid_service_snapshot_t *value, bool is_psk, bool is_auto);
static void end_read_phase(rfid_service_snapshot_t *value);
static void indicate_candidate(rfid_service_snapshot_t *value);
static void update_sense(rfid_read_sense_t *sense,
                         const lf_rfid_rmt_pulse_t *pulse,
                         rfid_service_snapshot_t *value);
static void observe_pulse(rfid_signal_stats_t *stats, const lf_rfid_rmt_pulse_t *pulse);
static esp_err_t describe_signal(const rfid_signal_stats_t *stats,
                                 bool is_psk,
                                 uint32_t window_ms,
                                 rfid_service_snapshot_t *value);
static esp_err_t
run_reader(const rfid_service_request_t *request, rfid_service_snapshot_t *value, int64_t deadline);
static esp_err_t read_config(rfid_service_snapshot_t *value, int64_t deadline);
static esp_err_t measure_field(const rfid_service_request_t *request,
                               rfid_service_snapshot_t *value,
                               int64_t deadline);
static esp_err_t run_transmitter(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline);
static esp_err_t run_raw_capture(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline);
static esp_err_t run_raw_emulate(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline);
static esp_err_t run_em4305_memory(const rfid_service_request_t *request,
                                   rfid_service_snapshot_t *value,
                                   int64_t deadline);
static esp_err_t query_transmit(const lf_rfid_rmt_pulse_t *pulses,
                                size_t count,
                                lf_rfid_rmt_pulse_t *received,
                                size_t capacity,
                                rfid_config_decoder_t *decoder,
                                rfid_service_snapshot_t *value,
                                int64_t deadline);

esp_err_t rfid_service_suggest_name(rfid_protocol_id_t protocol, char *out_name, size_t capacity) {
  return rfid_service_suggest_name_style(protocol, RFID_NAME_TOKEN, out_name, capacity);
}

esp_err_t rfid_service_suggest_name_style(rfid_protocol_id_t protocol,
                                          rfid_name_style_t style,
                                          char *out_name,
                                          size_t capacity) {
  if (!out_name || !capacity)
    return ESP_ERR_INVALID_ARG;
  out_name[0] = '\0';
  if ((unsigned)style >= RFID_NAME_COUNT)
    return ESP_ERR_INVALID_ARG;
  const rfid_protocol_info_t *info = rfid_protocol_info(protocol);
  if (info == NULL)
    return ESP_ERR_INVALID_ARG;
  char prefix[NAME_PREFIX_LENGTH + 1] = {0};
  for (size_t i = 0; i < NAME_PREFIX_LENGTH && info->name[i]; i++) {
    char c = info->name[i];
    prefix[i] = (c == '/' || c == ' ') ? '_' : c;
  }
  char value[NAME_VALUE_SIZE];
  bool is_first = style == RFID_NAME_DATE_FIRST || style == RFID_NAME_WORDS_FIRST;
  if (style == RFID_NAME_DATE || style == RFID_NAME_DATE_FIRST) {
    if (sys_time_state() != SYS_TIME_STATE_SYNCED)
      return ESP_ERR_INVALID_STATE;
    if (!sys_time_format_local(value, sizeof(value), NAME_DATE_FORMAT) ||
        strlen(value) != NAME_DATE_LENGTH)
      return ESP_FAIL;
  } else if (style == RFID_NAME_WORDS || style == RFID_NAME_WORDS_FIRST) {
    uint32_t pick = esp_random();
    size_t adjectives = sizeof(s_adjectives) / sizeof(s_adjectives[0]);
    size_t nouns = sizeof(s_nouns) / sizeof(s_nouns[0]);
    int length = snprintf(value,
                          sizeof(value),
                          "%s-%s",
                          s_adjectives[pick % adjectives],
                          s_nouns[(pick / adjectives) % nouns]);
    if (length <= 0 || (size_t)length >= sizeof(value))
      return ESP_ERR_INVALID_SIZE;
    if (is_first)
      value[0] = (char)(value[0] - 'a' + 'A');
  } else {
    snprintf(value, sizeof(value), "%08lX", (unsigned long)esp_random());
  }
  int size = snprintf(
      out_name, capacity, "%s_%s.rfid", is_first ? value : prefix, is_first ? prefix : value);
  if (size <= 0 || (size_t)size >= capacity) {
    out_name[0] = '\0';
    return ESP_ERR_INVALID_SIZE;
  }
  return ESP_OK;
}

bool rfid_service_is_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_is_creating || s_active != NULL;
  portEXIT_CRITICAL(&s_lock);
  return active;
}

esp_err_t rfid_service_shutdown(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_active = s_is_creating || s_active != NULL;
  bool uses_radio =
      is_active && rfid_service_uses_radio(s_active ? s_active->operation : s_request.operation);
  if (is_active && !s_is_shutting_down) {
    if (!s_active || s_active->stage != RFID_STAGE_STOPPING)
      s_is_cancelled = true;
    s_retry_cleanup = true;
  }
  s_is_shutting_down = true;
  portEXIT_CRITICAL(&s_lock);

  // Also close admission for synchronous clients. Only the owner can unwind an active job.
  rf_frontend_begin_lf_shutdown();
  if (uses_radio)
    return ESP_ERR_NOT_FINISHED;
  // A manual field can coexist with a file operation.
  esp_err_t error = lf_rfid_field_stop_checked();
  if (error == ESP_ERR_INVALID_STATE || (error == ESP_OK && is_active)) {
    return ESP_ERR_NOT_FINISHED;
  }
  return error;
}

static esp_err_t validate_operation(const rfid_service_request_t *request) {
  rfid_operation_t op = request->operation;
  if (request->is_archive && !rfid_service_allows_archive(op))
    return ESP_ERR_INVALID_ARG;
  if (op != RFID_OPERATION_FAVORITES && (request->favorite.action || request->favorite.page))
    return ESP_ERR_INVALID_ARG;
  if (op == RFID_OPERATION_TUNE) {
    if (!lf_rfid_drive_valid(request->drive.frequency_hz, request->drive.duty_permille)) {
      return ESP_ERR_INVALID_ARG;
    }
  } else if (request->drive.frequency_hz || request->drive.duty_permille) {
    return ESP_ERR_INVALID_ARG;
  }
  if (rfid_service_requires_folder_version(op)) {
    if (!rfid_service_file_request_valid(request))
      return ESP_ERR_INVALID_ARG;
    esp_err_t error = rfid_file_check_folder(request->folder, request->name);
    if (error == ESP_OK && op == RFID_OPERATION_MOVE) {
      error = rfid_file_check_folder(request->destination, NULL);
    } else if (error == ESP_OK && op == RFID_OPERATION_RAW_RENAME) {
      error = rfid_file_check_folder(request->folder, request->destination);
    }
    return error;
  }
  if (rfid_service_is_raw_radio(op)) {
    bool is_capture = op == RFID_OPERATION_RAW_CAPTURE;
    if ((is_capture &&
         (request->protocol != RFID_PROTOCOL_ASK && request->protocol != RFID_PROTOCOL_PSK)) ||
        (!is_capture && request->protocol != RFID_PROTOCOL_AUTO) || request->target != 0 ||
        request->record.length || !request->name[0] ||
        !rfid_text_raw_name_is_valid(request->name) || request->folder[0] ||
        request->destination[0] || request->favorite.action || request->include_folders ||
        !request->timeout_ms) {
      return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
  }
  if (op == RFID_OPERATION_EM4305_READ || op == RFID_OPERATION_EM4305_WRITE) {
    if (request->protocol != RFID_PROTOCOL_AUTO || request->target != RFID_PROGRAM_EM4305 ||
        request->record.length || request->name[0] || request->folder[0] ||
        request->destination[0] || request->include_folders || !request->has_password ||
        request->memory_address >= RFID_CONFIG_MEMORY_WORDS || !request->timeout_ms) {
      return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
  }
  if (rfid_service_is_measurement(op) &&
      (request->protocol != RFID_PROTOCOL_AUTO || request->target != RFID_PROGRAM_T5577 ||
       request->record.length || request->name[0] || request->destination[0] ||
       request->timeout_ms < RFID_FIELD_SAMPLE_MS || request->timeout_ms % RFID_FIELD_SAMPLE_MS)) {
    return ESP_ERR_INVALID_ARG;
  }
  bool is_group = request->protocol == RFID_PROTOCOL_ASK || request->protocol == RFID_PROTOCOL_PSK;
  bool needs_record = op == RFID_OPERATION_EMULATE || op == RFID_OPERATION_WRITE ||
                      op == RFID_OPERATION_SAVE || op == RFID_OPERATION_EDIT ||
                      op == RFID_OPERATION_INFO;
  bool needs_name = op == RFID_OPERATION_SAVE || op == RFID_OPERATION_LOAD ||
                    op == RFID_OPERATION_DELETE || op == RFID_OPERATION_RENAME ||
                    op == RFID_OPERATION_EDIT;
  if (op == RFID_OPERATION_PREPARE &&
      (request->protocol != RFID_PROTOCOL_AUTO || request->timeout_ms || request->record.length ||
       request->target != RFID_PROGRAM_T5577)) {
    return ESP_ERR_INVALID_ARG;
  }
  if (op == RFID_OPERATION_LAYOUT &&
      (!rfid_protocol_info(request->protocol) || request->record.length || request->timeout_ms ||
       request->target != RFID_PROGRAM_T5577)) {
    return ESP_ERR_INVALID_ARG;
  }
  if (op == RFID_OPERATION_CONFIG) {
    if (request->protocol != RFID_PROTOCOL_AUTO || request->timeout_ms || request->record.length ||
        request->name[0] || request->destination[0] ||
        (unsigned)request->target >= RFID_PROGRAM_COUNT) {
      return ESP_ERR_INVALID_ARG;
    }
    if (request->target != RFID_PROGRAM_EM4305)
      return ESP_ERR_NOT_SUPPORTED;
  }
  if ((op == RFID_OPERATION_SIGNAL && !is_group) ||
      (is_group && op != RFID_OPERATION_SIGNAL && op != RFID_OPERATION_READ) ||
      (!is_group && request->protocol != RFID_PROTOCOL_AUTO &&
       !rfid_protocol_info(request->protocol)) ||
      (!request->timeout_ms &&
       (op == RFID_OPERATION_READ || op == RFID_OPERATION_WRITE || op == RFID_OPERATION_SIGNAL)) ||
      (needs_record && (request->protocol != request->record.protocol ||
                        rfid_protocol_validate(&request->record) != ESP_OK)) ||
      ((op == RFID_OPERATION_RENAME) != (request->destination[0] != 0)) ||
      (needs_name && !request->name[0]) ||
      (request->name[0] && !needs_name && !rfid_service_is_listing(op) &&
       op != RFID_OPERATION_SIGNAL) ||
      (op == RFID_OPERATION_WRITE && (unsigned)request->target >= RFID_PROGRAM_COUNT)) {
    return ESP_ERR_INVALID_ARG;
  }
  if (request->include_folders || request->folder[0]) {
    if (request->include_folders ? !rfid_service_is_listing(op) : !needs_name) {
      return ESP_ERR_INVALID_ARG;
    }
    esp_err_t error =
        rfid_file_check_folder(request->folder, request->include_folders ? request->name : NULL);
    if (error != ESP_OK)
      return error;
  }
  if (request->name[0] && !request->include_folders) {
    esp_err_t error = rfid_file_check_name(request->name, op == RFID_OPERATION_SIGNAL);
    if (error != ESP_OK)
      return error;
  }
  if (op == RFID_OPERATION_RENAME) {
    return rfid_file_check_name(request->destination, false);
  }
  return ESP_OK;
}

esp_err_t rfid_service_start(const rfid_service_request_t *request, uint32_t *out_ticket) {
  if (out_ticket == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_ticket = 0;
  if (request == NULL || (unsigned)request->client >= RFID_CLIENT_COUNT ||
      (unsigned)request->operation >= RFID_OPERATION_COUNT ||
      request->timeout_ms > RFID_SERVICE_MAX_MS ||
      memchr(request->name, 0, sizeof(request->name)) == NULL ||
      memchr(request->folder, 0, sizeof(request->folder)) == NULL ||
      memchr(request->destination, 0, sizeof(request->destination)) == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  esp_err_t admission = validate_operation(request);
  if (admission != ESP_OK)
    return admission;
  portENTER_CRITICAL(&s_lock);
  if (s_is_shutting_down || s_is_creating || s_active != NULL) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  do {
    if (++s_next_ticket == 0)
      ++s_next_ticket;
  } while (find_locked(s_next_ticket) != NULL);
  uint32_t ticket = s_next_ticket;
  s_request = *request;
  s_desired_drive = request->drive;
  s_next_adjustment_window = 0;
  s_is_creating = true;
  s_discard_result = false;
  s_is_cancelled = false;
  s_retry_cleanup = false;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(worker,
                              "rfid",
                              WORKER_STACK_BYTES,
                              (void *)(uintptr_t)ticket,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    portENTER_CRITICAL(&s_lock);
    s_is_creating = false;
    s_request = (rfid_service_request_t){0};
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGE(TAG, "Worker allocation failed");
    led_signal_error();
    return ESP_ERR_NO_MEM;
  }
  portENTER_CRITICAL(&s_lock);
  activate_locked(ticket);
  portEXIT_CRITICAL(&s_lock);
  *out_ticket = ticket;
  return ESP_OK;
}

esp_err_t rfid_service_status(uint32_t ticket, rfid_service_snapshot_t *out_status) {
  if (out_status == NULL)
    return ESP_ERR_INVALID_ARG;
  if (ticket == 0) {
    *out_status = (rfid_service_snapshot_t){0};
    return ESP_ERR_INVALID_ARG;
  }
  portENTER_CRITICAL(&s_lock);
  const rfid_service_snapshot_t *result = find_locked(ticket);
  if (result != NULL)
    *out_status = *result;
  portEXIT_CRITICAL(&s_lock);
  if (result == NULL) {
    *out_status = (rfid_service_snapshot_t){0};
    return ESP_ERR_NOT_FOUND;
  }
  if (out_status->operation != RFID_OPERATION_READ || out_status->stage != RFID_STAGE_READING) {
    out_status->read_flags = 0;
  }
  // Only a write can have a diagnostic readback even when verification failed.
  if (out_status->stage != RFID_STAGE_DONE && out_status->operation != RFID_OPERATION_WRITE) {
    out_status->has_record = false;
    out_status->record = (rfid_protocol_record_t){0};
    out_status->files = (rfid_file_page_t){0};
  }
  if (rfid_service_opens_record(out_status->operation) && out_status->stage != RFID_STAGE_FAILED) {
    out_status->file_problem = (rfid_file_problem_t){0};
  }
  if (rfid_service_is_raw_analysis(out_status->operation) &&
      out_status->stage == RFID_STAGE_STOPPING) {
    out_status->raw = (rfid_file_raw_progress_t){0};
  }
  return ESP_OK;
}

esp_err_t
rfid_service_adjust(rfid_client_t client, uint32_t ticket, const rfid_service_drive_t *drive) {
  if ((unsigned)client >= RFID_CLIENT_COUNT || !ticket || drive == NULL ||
      !lf_rfid_drive_valid(drive->frequency_hz, drive->duty_permille)) {
    return ESP_ERR_INVALID_ARG;
  }
  esp_err_t error = ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_lock);
  if (s_active == &s_results[client] && s_active->ticket == ticket &&
      s_active->operation == RFID_OPERATION_TUNE && s_active->stage == RFID_STAGE_READING &&
      !s_is_cancelled && !s_discard_result && s_next_adjustment_window) {
    s_desired_drive = *drive;
    s_active->adjustment_window = s_next_adjustment_window;
    error = ESP_OK;
  }
  portEXIT_CRITICAL(&s_lock);
  return error;
}

esp_err_t rfid_service_stop(uint32_t ticket) {
  return stop_ticket(ticket, false);
}

esp_err_t rfid_service_detach(uint32_t ticket) {
  return stop_ticket(ticket, true);
}

// Either core can run first after task creation. A failed creation preserves the previous result.
static void activate_locked(uint32_t ticket) {
  if (!s_is_creating || s_next_ticket != ticket)
    return;
  s_active = &s_results[s_request.client];
  *s_active = (rfid_service_snapshot_t){.ticket = ticket,
                                        .active = true,
                                        .operation = s_request.operation,
                                        .stage = RFID_STAGE_STARTING};
  s_is_creating = false;
}

static rfid_service_snapshot_t *find_locked(uint32_t ticket) {
  for (unsigned i = 0; i < RFID_CLIENT_COUNT; i++) {
    if (s_results[i].ticket == ticket)
      return &s_results[i];
  }
  return NULL;
}

static esp_err_t stop_ticket(uint32_t ticket, bool discard) {
  if (ticket == 0)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  rfid_service_snapshot_t *result = find_locked(ticket);
  if (result != NULL && result == s_active) {
    if (result->stage != RFID_STAGE_STOPPING)
      s_is_cancelled = true;
    if (discard)
      s_discard_result = true;
    s_retry_cleanup = true;
  } else if (result != NULL && discard) {
    *result = (rfid_service_snapshot_t){0};
  }
  portEXIT_CRITICAL(&s_lock);
  return result != NULL ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static void update_locked(rfid_service_snapshot_t *value) {
  // An adjustment can arrive while the worker is measuring the previous setting.
  value->adjustment_window = s_active->adjustment_window;
  *s_active = *value;
}

static void publish(rfid_service_snapshot_t *value) {
  portENTER_CRITICAL(&s_lock);
  if (!value->active && s_discard_result) {
    *s_active = (rfid_service_snapshot_t){0};
  } else {
    update_locked(value);
  }
  if (!value->active)
    s_active = NULL;
  portEXIT_CRITICAL(&s_lock);
}

static bool is_cancelled(void) {
  portENTER_CRITICAL(&s_lock);
  bool result = s_is_cancelled;
  portEXIT_CRITICAL(&s_lock);
  return result;
}

static bool scan_cancelled(uint32_t scanned) {
  if (scanned && scanned % FILE_SCAN_BATCH == 0)
    vTaskDelay(1);
  return is_cancelled();
}

static bool raw_cancelled(uint32_t chunks, const rfid_file_raw_progress_t *progress) {
  if (chunks % FILE_SCAN_BATCH == 0 && progress->offset < progress->size) {
    portENTER_CRITICAL(&s_lock);
    if (!s_is_cancelled)
      s_active->raw = *progress;
    portEXIT_CRITICAL(&s_lock);
  }
  return scan_cancelled(chunks);
}

static esp_err_t close_radio(void) {
  esp_err_t error = lf_rfid_rmt_close();
  if (error == ESP_OK)
    error = lf_rfid_field_stop_checked();
  return error;
}
static esp_err_t check_deadline(int64_t deadline) {
  if (is_cancelled())
    return ESP_ERR_INVALID_STATE;
  return deadline != 0 && esp_timer_get_time() >= deadline ? ESP_ERR_TIMEOUT : ESP_OK;
}

static esp_err_t reader_delay(uint32_t delay_ms, int64_t deadline) {
  int64_t until = esp_timer_get_time() + (int64_t)delay_ms * US_PER_MS;
  while (esp_timer_get_time() < until) {
    esp_err_t error = check_deadline(deadline);
    if (error != ESP_OK)
      return error;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  return check_deadline(deadline);
}

static void record_event(rfid_service_read_activity_t *activity, rfid_service_read_event_t event) {
  uint8_t size = rfid_service_history_size(activity);
  if (size == RFID_READ_HISTORY_SIZE) {
    --size;
    memmove(activity->events, activity->events + 1, size);
  }
  activity->events[size] = event;
  activity->event_count++;
}

static void begin_read_phase(rfid_service_snapshot_t *value, bool is_psk, bool is_auto) {
  rfid_service_read_activity_t *activity = &value->read_activity;
  if (is_psk)
    activity->psk_starts++;
  else
    activity->ask_starts++;
  activity->last_mode = is_psk ? RFID_READ_PSK : RFID_READ_ASK;
  value->read_flags = activity->last_mode | (is_auto ? RFID_READ_AUTO : 0);
  record_event(activity, is_psk ? RFID_READ_EVENT_PSK : RFID_READ_EVENT_ASK);
  led_set_activity(LED_ACTIVITY_RFID, true);
}

static void end_read_phase(rfid_service_snapshot_t *value) {
  if (value->read_flags & RFID_READ_CANDIDATE) {
    record_event(&value->read_activity, RFID_READ_EVENT_CANDIDATE_END);
  }
  if (value->read_flags & RFID_READ_SIGNAL) {
    record_event(&value->read_activity, RFID_READ_EVENT_SIGNAL_END);
  }
  if (value->read_flags)
    led_set_activity(LED_ACTIVITY_RFID_READ_MASK, false);
  value->read_flags = 0;
}

static void indicate_candidate(rfid_service_snapshot_t *value) {
  if (value->read_flags & RFID_READ_CANDIDATE)
    return;
  value->read_flags |= RFID_READ_CANDIDATE;
  value->read_activity.candidate_starts++;
  record_event(&value->read_activity, RFID_READ_EVENT_CANDIDATE_START);
}

static void update_sense(rfid_read_sense_t *sense,
                         const lf_rfid_rmt_pulse_t *pulse,
                         rfid_service_snapshot_t *value) {
  if (pulse->level) {
    sense->pending_high_us = pulse->duration_us;
  } else if (sense->pending_high_us) {
    sense->high_us += sense->pending_high_us;
    sense->total_us += (uint64_t)sense->pending_high_us + pulse->duration_us;
    sense->pending_high_us = 0;
    if (++sense->pairs == SENSE_PAIRS) {
      uint64_t scaled = sense->high_us * SENSE_FIFTHS;
      bool present = scaled > sense->total_us && scaled < (SENSE_FIFTHS - 1) * sense->total_us;
      if (present && !sense->has_signal) {
        value->read_flags |= RFID_READ_SIGNAL;
        value->read_activity.signal_starts++;
        record_event(&value->read_activity, RFID_READ_EVENT_SIGNAL_START);
      } else if (!present && sense->has_signal) {
        value->read_flags &= (uint8_t)~RFID_READ_SIGNAL;
        record_event(&value->read_activity, RFID_READ_EVENT_SIGNAL_END);
      }
      *sense = (rfid_read_sense_t){.has_signal = present};
    }
  }
}

static esp_err_t start_reader(bool is_psk, int64_t deadline, uint32_t settle_ms) {
  esp_err_t error = check_deadline(deadline);
  if (error == ESP_OK)
    error = lf_rfid_rmt_open(LF_RFID_RMT_RECEIVE);
  if (error == ESP_OK)
    error = check_deadline(deadline);
  if (error == ESP_OK) {
    error = lf_rfid_field_start(is_psk ? PSK_CARRIER_HZ : LF_RFID_NOMINAL_HZ,
                                is_psk ? PSK_DUTY_PERMILLE : LF_RFID_DEFAULT_DUTY_PERMILLE);
  }
  if (error == ESP_OK)
    error = reader_delay(settle_ms, deadline);
  return error == ESP_OK ? lf_rfid_rmt_receive_start() : error;
}

static esp_err_t measure_field(const rfid_service_request_t *request,
                               rfid_service_snapshot_t *value,
                               int64_t deadline) {
  bool is_tuning = request->operation == RFID_OPERATION_TUNE;
  rfid_service_field_t *field = &value->field;
  lf_rfid_field_report_t sample = {0};
  uint16_t detected = 0;
  uint32_t limit = request->timeout_ms / RFID_FIELD_SAMPLE_MS;
  while (field->windows < limit) {
    esp_err_t error = check_deadline(deadline);
    if (error == ESP_ERR_TIMEOUT && field->windows)
      break;
    if (error != ESP_OK)
      return error;
    rfid_service_drive_t next = {0};
    if (is_tuning) {
      portENTER_CRITICAL(&s_lock);
      next = s_desired_drive;
      // No request can change the window whose settings were just selected.
      uint16_t following = field->windows + RFID_TUNE_WINDOW_LEAD;
      s_next_adjustment_window = following <= limit ? following : 0;
      portEXIT_CRITICAL(&s_lock);
      if (next.frequency_hz != field->drive.frequency_hz ||
          next.duty_permille != field->drive.duty_permille) {
        if (field->windows) {
          error = lf_rfid_field_pause();
        } else {
          lf_rfid_idle_levels_t levels;
          error = lf_rfid_check_idle_outputs(&levels);
        }
        if (error == ESP_OK)
          error = check_deadline(deadline);
        if (error == ESP_OK) {
          error = field->windows ? lf_rfid_field_resume(next.frequency_hz, next.duty_permille)
                                 : lf_rfid_field_start(next.frequency_hz, next.duty_permille);
        }
        if (error != ESP_OK)
          return error;
      }
    }
    if (is_cancelled())
      return ESP_ERR_INVALID_STATE;
    value->stage = RFID_STAGE_READING;
    publish(value);
    error = is_tuning ? lf_rfid_measure(RFID_FIELD_SAMPLE_MS, &sample)
                      : lf_rfid_listen_external(RFID_FIELD_SAMPLE_MS, &sample);
    if (error != ESP_OK)
      return error;
    // A bad window must not replace the last completed sample or confirm an adjustment.
    rfid_service_field_t completed = {
        .drive = next,
        .timer = {.frequency_hz = sample.generated_hz,
                  .duty_permille = sample.carrier_duty_permille},
        .measured_hz = sample.measured_hz,
        .data_edges = sample.data_edges,
        .windows = field->windows + 1U,
        .has_carrier = is_tuning ? sample.carrier_present
                                 : lf_rfid_external_field_present(sample.measured_hz)};
    if (sample.field_active != is_tuning || sample.window_ms != RFID_FIELD_SAMPLE_MS ||
        (is_tuning && sample.requested_hz != next.frequency_hz) ||
        !rfid_service_field_valid(&completed, is_tuning)) {
      return ESP_ERR_INVALID_RESPONSE;
    }
    if (is_cancelled())
      return ESP_ERR_INVALID_STATE;
    *field = completed;
    if (field->has_carrier)
      detected++;
    publish(value);
  }
  int length = snprintf(value->report,
                        sizeof(value->report),
                        "%s\nSamples  %u\nIn band  %u\nLast window  %u ms"
                        "\nField  %s\nMeasured  %lu Hz\nData edges  %lu",
                        is_tuning ? "Carrier tuning" : "External field",
                        field->windows,
                        detected,
                        RFID_FIELD_SAMPLE_MS,
                        field->has_carrier ? "Present" : "Absent",
                        (unsigned long)field->measured_hz,
                        (unsigned long)field->data_edges);
  if (length <= 0 || (size_t)length >= sizeof(value->report))
    return ESP_ERR_INVALID_SIZE;
  size_t available = sizeof(value->report) - (size_t)length;
  char *tail = value->report + length;
  if (is_tuning) {
    length = snprintf(tail,
                      available,
                      "\nTarget  %lu Hz\nTimer  %lu Hz\nDuty set  %u.%u%%"
                      "\nTimer duty  %u.%u%%\nCarrier stopped",
                      (unsigned long)field->drive.frequency_hz,
                      (unsigned long)field->timer.frequency_hz,
                      field->drive.duty_permille / TENTHS_PER_PERCENT,
                      field->drive.duty_permille % TENTHS_PER_PERCENT,
                      field->timer.duty_permille / TENTHS_PER_PERCENT,
                      field->timer.duty_permille % TENTHS_PER_PERCENT);
  } else {
    length = snprintf(tail, available, "\nPassive only");
  }
  return length > 0 && (size_t)length < available ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t read_config(rfid_service_snapshot_t *value, int64_t deadline) {
  typedef struct {
    rfid_config_decoder_t decoder;
    lf_rfid_rmt_pulse_t pulses[RX_BATCH_PULSES];
  } rfid_config_work_t;
  rfid_config_work_t *work = heap_caps_malloc(sizeof(*work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  esp_err_t error = ESP_ERR_NO_MEM;
  if (work == NULL) {
    ESP_LOGE(TAG, "Configuration workspace allocation failed");
    goto cleanup;
  }
  work->decoder = (rfid_config_decoder_t){0};
  size_t count = 0;
  error = rfid_config_request(work->pulses, LF_RFID_RMT_QUERY_PULSES, &count);
  if (error == ESP_OK)
    error = check_deadline(deadline);
  if (error == ESP_OK)
    error = lf_rfid_rmt_open(LF_RFID_RMT_QUERY);
  if (error == ESP_OK)
    error = check_deadline(deadline);
  if (error == ESP_OK)
    error = lf_rfid_rmt_receive_start();
  if (error == ESP_OK)
    error = check_deadline(deadline);
  if (error == ESP_OK)
    error = lf_rfid_rmt_transmit(work->pulses, count);
  if (error != ESP_OK)
    goto cleanup;
  value->stage = RFID_STAGE_READING;
  publish(value);
  bool is_sent = false;
  bool is_complete = false;
  while ((error = check_deadline(deadline)) == ESP_OK) {
    if (!is_sent) {
      error = lf_rfid_rmt_transmit_status(&is_sent);
      if (error != ESP_OK)
        break;
    }
    if (!is_complete) {
      count = 0;
      error = lf_rfid_rmt_receive_read(work->pulses, RX_BATCH_PULSES, &count, &is_complete);
      if (error != ESP_OK && error != ESP_ERR_NOT_FINISHED)
        break;
      if (count) {
        error = rfid_config_feed(&work->decoder, work->pulses, count);
        if (error != ESP_OK)
          break;
        value->pulses += count;
        publish(value);
      }
    }
    if (is_sent && is_complete) {
      error = check_deadline(deadline);
      if (error == ESP_OK) {
        error = rfid_config_describe(&work->decoder, value->report, sizeof(value->report));
      }
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
cleanup:
  free(work);
  return error;
}

static void observe_pulse(rfid_signal_stats_t *stats, const lf_rfid_rmt_pulse_t *pulse) {
  rfid_level_stats_t *level = pulse->level ? &stats->high : &stats->low;
  uint32_t width = pulse->duration_us;
  if (!level->count || width < level->min_us)
    level->min_us = width;
  if (width > level->max_us)
    level->max_us = width;
  level->time_us += width;
  level->count++;
  if (width < SHORT_PULSE_US)
    stats->short_count++;
  if (width >= LONG_PULSE_US)
    stats->long_count++;
}

static esp_err_t describe_signal(const rfid_signal_stats_t *stats,
                                 bool is_psk,
                                 uint32_t window_ms,
                                 rfid_service_snapshot_t *value) {
  const rfid_level_stats_t *high = &stats->high;
  const rfid_level_stats_t *low = &stats->low;
  uint32_t count = value->pulses;
  uint64_t total = high->time_us + low->time_us;
  uint32_t min_us =
      !high->count || (low->count && low->min_us < high->min_us) ? low->min_us : high->min_us;
  uint32_t max_us = high->max_us > low->max_us ? high->max_us : low->max_us;
  // Duty describes only the duration delivered by RMT, excluding idle and setup time.
  unsigned duty = total ? (unsigned)((high->time_us * DUTY_PERMILLE + total / 2U) / total) : 0;
  int length = snprintf(value->report,
                        sizeof(value->report),
                        "Signal  %s\nWindow  %lu ms\nPulses  %lu\nHigh  %lu\nLow  %lu"
                        "\nMin  %lu us\nMean  %lu us\nMax  %lu us",
                        is_psk ? "PSK" : "ASK",
                        (unsigned long)window_ms,
                        (unsigned long)count,
                        (unsigned long)high->count,
                        (unsigned long)low->count,
                        (unsigned long)min_us,
                        (unsigned long)(count ? total / count : 0),
                        (unsigned long)max_us);
  if (length < 0 || (size_t)length >= sizeof(value->report))
    goto overflow;
  size_t left = sizeof(value->report) - (size_t)length;
  char *tail = value->report + length;
  if (!total) {
    length = snprintf(tail, left, "\nNo pulses observed");
  } else {
    length = snprintf(tail,
                      left,
                      "\nObserved  %llu us\nHigh time  %u.%u%%"
                      "\nHigh mean  %lu us\nLow mean  %lu us"
                      "\nWidth distribution\n<%u us  %lu\n%u-%u us  %lu\n>=%u us  %lu%s",
                      (unsigned long long)total,
                      duty / TENTHS_PER_PERCENT,
                      duty % TENTHS_PER_PERCENT,
                      (unsigned long)(high->count ? high->time_us / high->count : 0),
                      (unsigned long)(low->count ? low->time_us / low->count : 0),
                      SHORT_PULSE_US,
                      (unsigned long)stats->short_count,
                      SHORT_PULSE_US,
                      LONG_PULSE_US - 1U,
                      (unsigned long)(count - stats->short_count - stats->long_count),
                      LONG_PULSE_US,
                      (unsigned long)stats->long_count,
                      high->count && low->count ? "" : "\nSingle level only");
  }
  if (length >= 0 && (size_t)length < left)
    return ESP_OK;
overflow:
  value->report[0] = '\0';
  return ESP_ERR_INVALID_SIZE;
}

static esp_err_t run_reader(const rfid_service_request_t *request,
                            rfid_service_snapshot_t *value,
                            int64_t deadline) {
  rfid_protocol_decoder_t *decoder = NULL;
  lf_rfid_rmt_pulse_t *pulses = NULL;
  bool is_signal = request->operation == RFID_OPERATION_SIGNAL;
  rfid_signal_stats_t stats = {0};
  bool is_verify = request->operation == RFID_OPERATION_WRITE;
  rfid_protocol_id_t protocol = is_verify ? request->record.protocol : request->protocol;
  esp_err_t error = is_signal ? ESP_OK : rfid_protocol_decoder_create(protocol, &decoder);
  if (error != ESP_OK)
    goto cleanup;
  pulses = heap_caps_malloc(RX_BATCH_PULSES * sizeof(*pulses), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (pulses == NULL) {
    ESP_LOGE(TAG, "Reader batch allocation failed");
    error = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  const rfid_protocol_info_t *info = rfid_protocol_info(protocol);
  bool is_psk = protocol == RFID_PROTOCOL_PSK || (info != NULL && !info->has_ask && info->has_psk);
  bool is_read = request->operation == RFID_OPERATION_READ;
  bool is_auto = protocol == RFID_PROTOCOL_AUTO;
  // Preserve short caller deadlines and the distinct verification and signal budgets.
  uint32_t settle_ms = is_read && request->timeout_ms >= READ_SETTLE_MS + READ_MODE_US / US_PER_MS
                           ? READ_SETTLE_MS
                           : 0;
  rfid_read_sense_t sense = {0};
  error = start_reader(is_psk, deadline, settle_ms);
  if (error != ESP_OK)
    goto cleanup;
  if (is_read)
    begin_read_phase(value, is_psk, is_auto);
  int64_t switch_after = esp_timer_get_time() + READ_MODE_US;
  value->stage = is_verify ? RFID_STAGE_VERIFYING : RFID_STAGE_READING;
  publish(value);
  error = ESP_ERR_TIMEOUT;
  while (!is_cancelled() && esp_timer_get_time() < deadline) {
    size_t count = 0;
    bool is_complete = false;
    esp_err_t received = lf_rfid_rmt_receive_read(pulses, RX_BATCH_PULSES, &count, &is_complete);
    if (received != ESP_OK && received != ESP_ERR_NOT_FINISHED) {
      error = received;
      goto cleanup;
    }
    uint8_t previous_flags = value->read_flags;
    for (size_t i = 0; i < count; i++) {
      rfid_protocol_record_t record;
      value->pulses++;
      if (is_signal) {
        observe_pulse(&stats, &pulses[i]);
        continue;
      }
      if (is_read)
        update_sense(&sense, &pulses[i], value);
      esp_err_t decoded = rfid_protocol_decoder_feed(decoder, &pulses[i], &record);
      if (decoded != ESP_OK && decoded != ESP_ERR_NOT_FOUND) {
        error = decoded;
        goto cleanup;
      }
      if (decoded == ESP_OK) {
        // A full confirmation can arrive before the first progress snapshot.
        if (is_read)
          indicate_candidate(value);
        value->record = record;
        value->has_record = true;
        error = !is_verify || (record.protocol == request->record.protocol &&
                               record.length == request->record.length &&
                               memcmp(record.data, request->record.data, record.length) == 0)
                    ? ESP_OK
                    : ESP_ERR_INVALID_RESPONSE;
        goto cleanup;
      }
    }
    if (is_read && !(value->read_flags & RFID_READ_CANDIDATE) &&
        rfid_protocol_decoder_has_candidate(decoder)) {
      indicate_candidate(value);
    }
    // Only visible state changes reach the LED task, never individual edges.
    uint8_t changes = previous_flags ^ value->read_flags;
    if (changes & RFID_READ_SIGNAL) {
      led_set_activity(LED_ACTIVITY_RFID_SIGNAL, (value->read_flags & RFID_READ_SIGNAL) != 0);
    }
    if (changes & RFID_READ_CANDIDATE) {
      led_set_activity(LED_ACTIVITY_RFID_CONFIRM, (value->read_flags & RFID_READ_CANDIDATE) != 0);
    }
    publish(value);
    if (check_deadline(deadline) != ESP_OK)
      break;
    if (is_read && (is_auto || protocol == RFID_PROTOCOL_PSK) &&
        esp_timer_get_time() >= switch_after) {
      end_read_phase(value);
      publish(value);
      error = close_radio();
      if (error == ESP_OK)
        error = reader_delay(READ_DROP_MS, deadline);
      if (error != ESP_OK)
        break;
      if (is_auto)
        is_psk = !is_psk;
      sense = (rfid_read_sense_t){0};
      error = rfid_protocol_decoder_reset(decoder);
      if (error != ESP_OK)
        break;
      error = start_reader(is_psk, deadline, settle_ms);
      if (error != ESP_OK)
        break;
      begin_read_phase(value, is_psk, is_auto);
      publish(value);
      switch_after = esp_timer_get_time() + READ_MODE_US;
      error = ESP_ERR_TIMEOUT;
    } else if (is_complete) {
      esp_err_t restarted = lf_rfid_rmt_receive_start();
      if (restarted != ESP_OK) {
        error = restarted;
        goto cleanup;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  if (is_signal && !is_cancelled()) {
    error = describe_signal(&stats, is_psk, request->timeout_ms, value);
  }
cleanup:
  if (request->operation == RFID_OPERATION_READ)
    end_read_phase(value);
  rfid_protocol_decoder_free(decoder);
  free(pulses);
  return error;
}

static bool encoding_cancelled(void *context) {
  return check_deadline(*(const int64_t *)context) != ESP_OK;
}

static esp_err_t run_transmitter(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline) {
  bool is_write = request->operation == RFID_OPERATION_WRITE;
  size_t capacity = is_write ? RFID_PROGRAM_PULSE_MAX : RFID_PROTOCOL_FRAME_MAX;
  lf_rfid_rmt_pulse_t *pulses =
      heap_caps_malloc(capacity * sizeof(*pulses), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (pulses == NULL) {
    ESP_LOGE(TAG, "Transmit waveform allocation failed");
    return ESP_ERR_NO_MEM;
  }
  size_t count = 0;
  esp_err_t error;
  if (is_write) {
    rfid_program_plan_t plan;
    error = rfid_protocol_program(&request->record, request->target, &plan);
    if (error == ESP_OK) {
      rfid_program_wave_t wave = {.pulses = pulses, .capacity = capacity};
      error = rfid_program_build(&plan, &wave);
      count = wave.count;
    }
  } else {
    const rfid_protocol_encode_request_t encode = {.record = &request->record,
                                                   .pulses = pulses,
                                                   .capacity = capacity,
                                                   .is_cancelled = encoding_cancelled,
                                                   .context = &deadline};
    error = rfid_protocol_encode_controlled(&encode, &count);
    if (error == ESP_ERR_INVALID_STATE && check_deadline(deadline) == ESP_ERR_TIMEOUT) {
      error = ESP_ERR_TIMEOUT;
    }
  }
  if (error == ESP_OK)
    error = check_deadline(deadline);
  if (error == ESP_OK) {
    error = lf_rfid_rmt_open(is_write ? LF_RFID_RMT_PROGRAM : LF_RFID_RMT_EMULATE);
    if (error == ESP_OK)
      error = check_deadline(deadline);
    if (error == ESP_OK) {
      // An uncertain transmit result never permits another programming attempt.
      value->write_submitted = is_write;
      error = lf_rfid_rmt_transmit(pulses, count);
    }
  }
  free(pulses);
  if (error != ESP_OK || is_cancelled())
    return error;
  value->stage = is_write ? RFID_STAGE_WRITING : RFID_STAGE_EMULATING;
  publish(value);
  while (!is_cancelled() && (deadline == 0 || esp_timer_get_time() < deadline)) {
    bool is_done = false;
    error = lf_rfid_rmt_transmit_status(&is_done);
    if (error != ESP_OK)
      return error;
    if (is_done) {
      if (!is_write)
        return ESP_ERR_INVALID_RESPONSE;
      error = close_radio();
      if (error != ESP_OK)
        return error;
      vTaskDelay(pdMS_TO_TICKS(WRITE_SETTLE_MS));
      error = check_deadline(deadline);
      if (error != ESP_OK)
        return error;
      return run_reader(request, value, deadline);
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  return is_cancelled() ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t run_raw_capture(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline) {
  lf_rfid_rmt_pulse_t *pulses = heap_caps_malloc(LF_RFID_RMT_MAX_PULSES * sizeof(*pulses),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pulses) {
    ESP_LOGE(TAG, "RAW capture allocation failed");
    return ESP_ERR_NO_MEM;
  }
  bool is_psk = request->protocol == RFID_PROTOCOL_PSK;
  esp_err_t error = start_reader(is_psk, deadline, 0);
  size_t captured = 0;
  if (error == ESP_OK) {
    value->stage = RFID_STAGE_READING;
    publish(value);
  }
  while (error == ESP_OK && !is_cancelled() && esp_timer_get_time() < deadline) {
    lf_rfid_rmt_pulse_t batch[RX_BATCH_PULSES];
    size_t count = 0;
    bool complete = false;
    error = lf_rfid_rmt_receive_read(batch, RX_BATCH_PULSES, &count, &complete);
    if (error != ESP_OK && error != ESP_ERR_NOT_FINISHED)
      break;
    if (count > LF_RFID_RMT_MAX_PULSES - captured) {
      error = ESP_ERR_INVALID_SIZE;
      break;
    }
    memcpy(pulses + captured, batch, count * sizeof(*pulses));
    captured += count;
    value->pulses = captured;
    if (count)
      publish(value);
    if (complete) {
      if (captured)
        break;
      error = lf_rfid_rmt_receive_start();
    }
    if (error == ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  if (error == ESP_OK && !captured)
    error = ESP_ERR_TIMEOUT;
  if (error == ESP_OK && !is_cancelled()) {
    error = close_radio();
    if (error == ESP_OK)
      error = rfid_file_raw_save_in(
          request->folder, request->name, request->is_archive, pulses, captured);
  }
  free(pulses);
  return error;
}

static esp_err_t run_raw_emulate(const rfid_service_request_t *request,
                                 rfid_service_snapshot_t *value,
                                 int64_t deadline) {
  lf_rfid_rmt_pulse_t *pulses = heap_caps_malloc(LF_RFID_RMT_MAX_PULSES * sizeof(*pulses),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pulses) {
    ESP_LOGE(TAG, "RAW replay allocation failed");
    return ESP_ERR_NO_MEM;
  }
  size_t count = 0;
  esp_err_t error = rfid_file_raw_load_in(
      request->folder, request->name, request->is_archive, pulses, LF_RFID_RMT_MAX_PULSES, &count);
  if (error == ESP_OK)
    error = lf_rfid_rmt_open(LF_RFID_RMT_EMULATE);
  if (error == ESP_OK)
    error = lf_rfid_rmt_transmit(pulses, count);
  if (error == ESP_OK) {
    value->pulses = count;
    value->stage = RFID_STAGE_EMULATING;
    publish(value);
  }
  free(pulses);
  if (error != ESP_OK)
    return error;
  while (!is_cancelled() && esp_timer_get_time() < deadline) {
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  return is_cancelled() ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t query_transmit(const lf_rfid_rmt_pulse_t *pulses,
                                size_t count,
                                lf_rfid_rmt_pulse_t *received,
                                size_t capacity,
                                rfid_config_decoder_t *decoder,
                                rfid_service_snapshot_t *value,
                                int64_t deadline) {
  esp_err_t error = lf_rfid_rmt_receive_start();
  if (error == ESP_OK)
    error = lf_rfid_rmt_transmit(pulses, count);
  bool sent = false;
  bool complete = false;
  while (error == ESP_OK && !is_cancelled() && esp_timer_get_time() < deadline) {
    if (!sent)
      error = lf_rfid_rmt_transmit_status(&sent);
    if (error != ESP_OK)
      break;
    size_t received_count = 0;
    if (!complete) {
      esp_err_t read_error =
          lf_rfid_rmt_receive_read(received, capacity, &received_count, &complete);
      if (read_error != ESP_OK && read_error != ESP_ERR_NOT_FINISHED)
        error = read_error;
      if (error == ESP_OK && decoder) {
        error = rfid_config_feed(decoder, received, received_count);
      }
      value->pulses += received_count;
      if (received_count)
        publish(value);
    }
    if (error == ESP_OK && sent && complete)
      return ESP_OK;
    if (error == ESP_OK)
      vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  if (error == ESP_OK)
    error = is_cancelled() ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
  return error;
}

static esp_err_t run_em4305_memory(const rfid_service_request_t *request,
                                   rfid_service_snapshot_t *value,
                                   int64_t deadline) {
  lf_rfid_rmt_pulse_t *command = heap_caps_malloc(RFID_PROGRAM_PULSE_MAX * sizeof(*command),
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  lf_rfid_rmt_pulse_t *received =
      heap_caps_malloc(RX_BATCH_PULSES * sizeof(*received), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!command || !received) {
    ESP_LOGE(TAG, "EM4305 command allocation failed");
    free(command);
    free(received);
    return ESP_ERR_NO_MEM;
  }
  value->stage = RFID_STAGE_READING;
  publish(value);
  esp_err_t error = lf_rfid_rmt_open(LF_RFID_RMT_QUERY);
  size_t count = 0;
  rfid_program_wave_t wave = {.pulses = command, .capacity = RFID_PROGRAM_PULSE_MAX};
  if (error == ESP_OK)
    error = rfid_program_build_em4305_login(request->password, &wave);
  if (error == ESP_OK) {
    error = query_transmit(command, wave.count, received, RX_BATCH_PULSES, NULL, value, deadline);
  }
  if (error == ESP_OK && request->operation == RFID_OPERATION_EM4305_READ) {
    error = rfid_config_request_word(
        request->memory_address, command, LF_RFID_RMT_QUERY_PULSES, &count);
    rfid_config_decoder_t decoder = {0};
    rfid_config_decoder_accept_any_word(&decoder);
    if (error == ESP_OK) {
      error = query_transmit(command, count, received, RX_BATCH_PULSES, &decoder, value, deadline);
    }
    uint32_t word = 0;
    if (error == ESP_OK)
      error = rfid_config_word(&decoder, &word);
    if (error == ESP_OK) {
      int length = snprintf(value->report,
                            sizeof(value->report),
                            "EM4305  Word %u\nData  %08lX\nAuthenticated  Yes",
                            (unsigned)request->memory_address,
                            (unsigned long)word);
      if (length <= 0 || (size_t)length >= sizeof(value->report))
        error = ESP_ERR_INVALID_SIZE;
    }
  } else if (error == ESP_OK) {
    rfid_em4305_command_t write = {.password = request->password,
                                   .address = request->memory_address,
                                   .data = request->memory_data};
    error = rfid_program_build_em4305_write(&write, &wave);
    if (error == ESP_OK) {
      error = query_transmit(command, wave.count, received, RX_BATCH_PULSES, NULL, value, deadline);
    }
    if (error == ESP_OK) {
      error = rfid_config_request_word(
          request->memory_address, command, LF_RFID_RMT_QUERY_PULSES, &count);
      rfid_config_decoder_t decoder = {0};
      rfid_config_decoder_accept_any_word(&decoder);
      if (error == ESP_OK) {
        error =
            query_transmit(command, count, received, RX_BATCH_PULSES, &decoder, value, deadline);
      }
      uint32_t readback = 0;
      if (error == ESP_OK)
        error = rfid_config_word(&decoder, &readback);
      if (error == ESP_OK && readback != request->memory_data)
        error = ESP_ERR_INVALID_RESPONSE;
    }
    if (error == ESP_OK) {
      int length = snprintf(value->report,
                            sizeof(value->report),
                            "EM4305  Word %u\nWrite  %08lX\nAuthenticated  Yes",
                            (unsigned)request->memory_address,
                            (unsigned long)request->memory_data);
      if (length <= 0 || (size_t)length >= sizeof(value->report))
        error = ESP_ERR_INVALID_SIZE;
    }
  }
  free(command);
  free(received);
  return error;
}

static void worker(void *context) {
  uint32_t ticket = (uintptr_t)context;
  portENTER_CRITICAL(&s_lock);
  activate_locked(ticket);
  if (s_active == NULL || ticket != s_active->ticket) {
    portEXIT_CRITICAL(&s_lock);
    vTaskDelete(NULL);
    return;
  }
  rfid_service_request_t request = s_request;
  s_request = (rfid_service_request_t){0};
  rfid_service_snapshot_t value = *s_active;
  portEXIT_CRITICAL(&s_lock);
  bool has_power = false;
  bool has_reservation = false;
  bool has_tx_indicator = false;
  value.error = power_manager_no_sleep_acquire();
  has_power = value.error == ESP_OK;
  bool is_signal = request.operation == RFID_OPERATION_SIGNAL;
  bool is_config = request.operation == RFID_OPERATION_CONFIG;
  bool is_measurement = rfid_service_is_measurement(request.operation);
  bool needs_radio = rfid_service_uses_radio(request.operation);
  bool is_completed = false;
  if (has_power && is_signal && request.name[0] && !is_cancelled()) {
    value.error = rfid_file_check_report_destination(request.name);
  }
  if (has_power && value.error == ESP_OK && !is_cancelled() && needs_radio) {
    value.error = rf_frontend_reserve(RF_FRONTEND_LF_125KHZ);
    has_reservation = value.error == ESP_OK;
  }
  if (has_reservation && !is_cancelled())
    value.error = lf_rfid_init();
  if (has_reservation && value.error == ESP_OK && !is_cancelled()) {
    // Show ownership even if navigation or disconnect hides the operation.
    has_tx_indicator = request.operation == RFID_OPERATION_EMULATE ||
                       request.operation == RFID_OPERATION_WRITE ||
                       request.operation == RFID_OPERATION_RAW_EMULATE ||
                       request.operation == RFID_OPERATION_EM4305_WRITE;
    if (has_tx_indicator)
      led_set_activity(LED_ACTIVITY_RFID_TX, true);
    uint32_t timeout = is_config ? CONFIG_TIMEOUT_MS : request.timeout_ms;
    int64_t deadline = timeout ? esp_timer_get_time() + (int64_t)timeout * US_PER_MS : 0;
    if (request.operation == RFID_OPERATION_RAW_CAPTURE) {
      value.error = run_raw_capture(&request, &value, deadline);
    } else if (request.operation == RFID_OPERATION_RAW_EMULATE) {
      value.error = run_raw_emulate(&request, &value, deadline);
    } else if (request.operation == RFID_OPERATION_EM4305_READ ||
               request.operation == RFID_OPERATION_EM4305_WRITE) {
      value.error = run_em4305_memory(&request, &value, deadline);
    } else if (is_measurement) {
      value.error = measure_field(&request, &value, deadline);
    } else if (is_config) {
      value.error = read_config(&value, deadline);
    } else if (request.operation == RFID_OPERATION_READ || is_signal) {
      value.error = run_reader(&request, &value, deadline);
    } else {
      value.error = run_transmitter(&request, &value, deadline);
    }
    if (is_signal && value.error == ESP_OK && request.name[0] && !is_cancelled()) {
      value.error = close_radio();
      if (value.error == ESP_OK && !is_cancelled()) {
        value.error = rfid_file_save_report(request.name, value.report);
        is_completed = true;
      }
    }
  }
  if (has_power && !needs_radio && !is_cancelled()) {
    switch (request.operation) {
      case RFID_OPERATION_PREPARE:
        value.error = rfid_file_prepare_library();
        break;
      case RFID_OPERATION_SAVE:
        value.error = rfid_file_save_in(request.folder, request.name, &request.record);
        break;
      case RFID_OPERATION_LOAD:
        value.error = rfid_file_load_checked(
            request.folder, request.name, &value.record, &value.file_problem);
        value.has_record = value.error == ESP_OK;
        break;
      case RFID_OPERATION_LOCATE:
        value.error = rfid_file_locate(request.folder, request.name, scan_cancelled, &value.files);
        break;
      case RFID_OPERATION_RAW_LOCATE:
        value.error =
            rfid_file_locate_raw(request.folder, request.name, scan_cancelled, &value.files);
        break;
      case RFID_OPERATION_RAW_LIST:
        value.error =
            rfid_file_browse_raw(request.folder, request.name, scan_cancelled, &value.files);
        break;
      case RFID_OPERATION_RAW_ANALYZE:
      case RFID_OPERATION_RAW_PAIR: {
        rfid_file_raw_scan_t scan = {.is_cancelled = raw_cancelled,
                                     .is_pair = request.operation == RFID_OPERATION_RAW_PAIR};
        value.error = rfid_file_analyze_raw(
            request.folder, request.name, request.is_archive, &scan, value.report);
        value.raw = scan.progress;
        break;
      }
      case RFID_OPERATION_FILE_INFO:
        value.error =
            rfid_file_describe(request.folder, request.name, request.is_archive, value.report);
        break;
      case RFID_OPERATION_SEARCH:
        value.error = rfid_file_search(request.query,
                                       request.folder,
                                       request.name,
                                       request.is_archive,
                                       scan_cancelled,
                                       &value.paths);
        break;
      case RFID_OPERATION_CREATE_FOLDER:
        value.error = rfid_file_create_folder(request.folder);
        break;
      case RFID_OPERATION_MOVE:
        value.error = rfid_file_move(request.folder, request.name, request.destination);
        break;
      case RFID_OPERATION_RAW_RENAME:
        value.error = rfid_file_raw_rename(request.folder, request.name, request.destination);
        break;
      case RFID_OPERATION_RAW_DELETE:
        value.error = rfid_file_raw_delete(request.folder, request.name);
        break;
      case RFID_OPERATION_FAVORITES:
        value.error = rfid_file_favorites(
            &request.favorite, request.folder, request.name, scan_cancelled, &value.favorites);
        break;
      case RFID_OPERATION_LIST:
        value.error =
            request.include_folders
                ? rfid_file_browse(request.folder, request.name, scan_cancelled, &value.files)
                : rfid_file_list_controlled(request.name, scan_cancelled, &value.files);
        break;
      case RFID_OPERATION_DELETE:
        value.error = rfid_file_delete_in(request.folder, request.name);
        break;
      case RFID_OPERATION_RENAME:
        if (!strcmp(request.name, request.destination)) {
          // Revalidate the current name without rewriting the file or publishing its contents.
          rfid_protocol_record_t existing;
          value.error = rfid_file_load_in(request.folder, request.name, &existing);
        } else {
          value.error = rfid_file_rename_in(request.folder, request.name, request.destination);
        }
        break;
      case RFID_OPERATION_EDIT:
        value.error = rfid_file_edit_checked(
            request.folder, request.name, &request.record, &value.file_problem);
        break;
      case RFID_OPERATION_LAYOUT:
        value.error =
            rfid_protocol_describe_layout(request.protocol, value.report, sizeof(value.report));
        break;
      case RFID_OPERATION_INFO:
        value.error = rfid_protocol_describe(&request.record, value.report, sizeof(value.report));
        break;
      default:
        value.error = ESP_ERR_INVALID_ARG;
        break;
    }
    is_completed = !(rfid_service_is_listing(request.operation) ||
                     request.operation == RFID_OPERATION_SEARCH ||
                     request.operation == RFID_OPERATION_FAVORITES ||
                     rfid_service_is_raw_analysis(request.operation)) ||
                   value.error != ESP_ERR_NOT_FINISHED;
  }
  // Stop during teardown may expedite cleanup, but must preserve the observed result.
  value.stage = RFID_STAGE_STOPPING;
  portENTER_CRITICAL(&s_lock);
  bool was_cancelled = s_is_cancelled && !is_completed && !value.has_record;
  if (was_cancelled) {
    value.error = ESP_OK;
    if (rfid_service_is_raw_analysis(request.operation))
      value.raw = (rfid_file_raw_progress_t){0};
  }
  update_locked(&value);
  portEXIT_CRITICAL(&s_lock);
  bool is_first = true;
  int64_t retry_at = 0;
  esp_err_t previous_cleanup = ESP_OK;
  while (has_reservation || has_power) {
    portENTER_CRITICAL(&s_lock);
    bool retry = s_retry_cleanup;
    s_retry_cleanup = false;
    portEXIT_CRITICAL(&s_lock);
    if (!is_first && !retry && esp_timer_get_time() < retry_at) {
      vTaskDelay(pdMS_TO_TICKS(CLEANUP_POLL_MS));
      continue;
    }
    is_first = false;
    retry_at = esp_timer_get_time() + CLEANUP_RETRY_US;
    esp_err_t error = ESP_OK;
    if (has_reservation) {
      error = close_radio();
      if (error == ESP_OK && has_tx_indicator) {
        led_set_activity(LED_ACTIVITY_RFID_TX, false);
        has_tx_indicator = false;
      }
      if (error == ESP_OK)
        error = rf_frontend_unreserve(RF_FRONTEND_LF_125KHZ);
      if (error == ESP_OK)
        has_reservation = false;
    }
    if (error == ESP_OK && has_power) {
      error = power_manager_no_sleep_release();
      if (error == ESP_OK)
        has_power = false;
    }
    value.cleanup_error = error;
    publish(&value);
    if (error != ESP_OK && error != previous_cleanup) {
      ESP_LOGE(TAG,
               "Cleanup retained for ticket %lu: %s",
               (unsigned long)ticket,
               esp_err_to_name(error));
      led_signal_error();
    }
    previous_cleanup = error;
  }
  if (!was_cancelled && value.error == ESP_OK) {
    if (rfid_service_adjustment_pending(&value)) {
      static const char warning[] = "\nLast adjustment not sampled";
      size_t length = strnlen(value.report, sizeof(value.report));
      if (length > sizeof(value.report) - sizeof(warning))
        value.error = ESP_ERR_INVALID_SIZE;
      else
        memcpy(value.report + length, warning, sizeof(warning));
    }
    const char *folder = request.include_folders ? request.folder : NULL;
    if ((request.operation == RFID_OPERATION_FAVORITES &&
         !rfid_text_favorites_are_valid(
             &value.favorites, &request.favorite, request.folder, request.name)) ||
        (request.operation == RFID_OPERATION_SEARCH &&
         !rfid_text_results_are_valid(
             &value.paths, request.query, request.folder, request.name, request.is_archive)) ||
        (rfid_service_is_listing(request.operation) &&
         !rfid_service_page_matches(request.operation, &value.files, folder, request.name)) ||
        (rfid_service_has_report(request.operation) && !rfid_text_report_is_valid(value.report))) {
      value.error = ESP_ERR_INVALID_RESPONSE;
    }
  }
  value.active = false;
  value.stage = was_cancelled           ? RFID_STAGE_CANCELLED
                : value.error == ESP_OK ? RFID_STAGE_DONE
                                        : RFID_STAGE_FAILED;
  if (value.operation == RFID_OPERATION_READ && value.stage == RFID_STAGE_DONE) {
    record_event(&value.read_activity, RFID_READ_EVENT_DONE);
  }
  publish(&value);
  if (value.stage == RFID_STAGE_DONE && rfid_service_adjustment_pending(&value)) {
    ESP_LOGW(TAG, "Ticket %lu ended before sampling the last adjustment", (unsigned long)ticket);
    led_signal_warning();
  } else if (value.error == ESP_OK && value.operation == RFID_OPERATION_PREPARE &&
             request.client == RFID_CLIENT_UI) {
    ESP_LOGD(TAG, "Library check ended: %u", (unsigned)value.stage);
  } else if (value.error == ESP_OK) {
    ESP_LOGI(TAG, "Ticket %lu completed: %u", (unsigned long)ticket, (unsigned)value.stage);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Ticket %lu failed: %s", (unsigned long)ticket, esp_err_to_name(value.error));
    led_signal_error();
  }
  vTaskDelete(NULL);
}
