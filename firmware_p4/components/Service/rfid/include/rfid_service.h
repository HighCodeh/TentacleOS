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

#ifndef RFID_SERVICE_H
#define RFID_SERVICE_H

#include "lf_rfid.h"
#include "rfid_protocol.h"
#include "rfid_file.h"
#include "rfid_text.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RFID_SERVICE_MAX_MS    120000U
#define RFID_SIGNAL_DEFAULT_MS 2000U
#define RFID_FIELD_SAMPLE_MS   100U
#define RFID_FIELD_DEFAULT_MS  5000U
#define RFID_TUNE_DEFAULT_MS   15000U
// One window can be in flight before the worker selects the next setting.
#define RFID_TUNE_WINDOW_LEAD 2U

#define RFID_READ_ASK          0x01U
#define RFID_READ_PSK          0x02U
#define RFID_READ_SIGNAL       0x04U
#define RFID_READ_CANDIDATE    0x08U
#define RFID_READ_AUTO         0x10U
#define RFID_READ_HISTORY_SIZE 8U

typedef enum {
  RFID_READ_EVENT_NONE,
  RFID_READ_EVENT_ASK,
  RFID_READ_EVENT_PSK,
  RFID_READ_EVENT_SIGNAL_START,
  RFID_READ_EVENT_SIGNAL_END,
  RFID_READ_EVENT_CANDIDATE_START,
  RFID_READ_EVENT_CANDIDATE_END,
  RFID_READ_EVENT_DONE,
  RFID_READ_EVENT_COUNT
} rfid_service_read_event_t;

typedef enum {
  RFID_NAME_TOKEN,
  RFID_NAME_DATE,
  RFID_NAME_DATE_FIRST,
  RFID_NAME_WORDS,
  RFID_NAME_WORDS_FIRST,
  RFID_NAME_COUNT
} rfid_name_style_t;

typedef enum {
  RFID_OPERATION_READ,
  RFID_OPERATION_EMULATE,
  RFID_OPERATION_WRITE,
  RFID_OPERATION_SAVE,
  RFID_OPERATION_LOAD,
  RFID_OPERATION_LIST,
  RFID_OPERATION_DELETE,
  RFID_OPERATION_RENAME,
  RFID_OPERATION_EDIT,
  RFID_OPERATION_INFO,
  RFID_OPERATION_SIGNAL,
  RFID_OPERATION_LAYOUT,
  RFID_OPERATION_CONFIG,
  RFID_OPERATION_FIELD,
  RFID_OPERATION_TUNE,
  RFID_OPERATION_PREPARE,
  RFID_OPERATION_LOCATE,
  RFID_OPERATION_RAW_LIST,
  RFID_OPERATION_RAW_ANALYZE,
  RFID_OPERATION_FILE_INFO,
  RFID_OPERATION_SEARCH,
  RFID_OPERATION_CREATE_FOLDER,
  RFID_OPERATION_MOVE,
  RFID_OPERATION_FAVORITES,
  RFID_OPERATION_RAW_RENAME,
  RFID_OPERATION_RAW_DELETE,
  RFID_OPERATION_RAW_LOCATE,
  RFID_OPERATION_RAW_PAIR,
  RFID_OPERATION_RAW_CAPTURE,
  RFID_OPERATION_RAW_EMULATE,
  RFID_OPERATION_EM4305_READ,
  RFID_OPERATION_EM4305_WRITE,
  RFID_OPERATION_COUNT
} rfid_operation_t;
typedef enum {
  RFID_STAGE_IDLE,
  RFID_STAGE_STARTING,
  RFID_STAGE_READING,
  RFID_STAGE_EMULATING,
  RFID_STAGE_WRITING,
  RFID_STAGE_VERIFYING,
  RFID_STAGE_STOPPING,
  RFID_STAGE_DONE,
  RFID_STAGE_CANCELLED,
  RFID_STAGE_FAILED,
  RFID_STAGE_COUNT
} rfid_stage_t;
typedef enum {
  RFID_CLIENT_UI,
  RFID_CLIENT_CONSOLE,
  RFID_CLIENT_HOST_LINK,
  RFID_CLIENT_COUNT
} rfid_client_t;

typedef struct {
  uint32_t frequency_hz;
  uint16_t duty_permille;
} rfid_service_drive_t;

typedef struct {
  rfid_service_drive_t drive;
  rfid_service_drive_t timer;
  uint32_t measured_hz;
  uint32_t data_edges;
  uint16_t windows;
  bool has_carrier;
} rfid_service_field_t;

/* Lifetime totals for one Read ticket. Live flags distinguish ongoing from ended indications. */
typedef struct {
  uint32_t signal_starts;
  uint8_t ask_starts;
  uint8_t psk_starts;
  uint8_t candidate_starts;
  uint8_t last_mode;
  uint32_t event_count;
  uint8_t events[RFID_READ_HISTORY_SIZE];
} rfid_service_read_activity_t;

typedef struct {
  rfid_client_t client;
  rfid_operation_t operation;
  rfid_protocol_id_t protocol;
  rfid_program_target_t target;
  uint32_t timeout_ms;
  rfid_service_drive_t drive;
  rfid_protocol_record_t record;
  char name[RFID_FILE_NAME_SIZE];
  union {
    char destination[RFID_FILE_NAME_SIZE];
    char query[RFID_FILE_NAME_SIZE];
  };
  char folder[RFID_FILE_NAME_SIZE];
  rfid_file_favorite_query_t favorite;
  bool include_folders;
  bool is_archive;
  bool has_password;
  uint8_t memory_address;
  uint32_t password;
  uint32_t memory_data;
} rfid_service_request_t;
typedef struct {
  uint32_t ticket;
  rfid_operation_t operation;
  rfid_stage_t stage;
  bool active;
  bool has_record;
  bool write_submitted;
  uint8_t read_flags;
  rfid_service_read_activity_t read_activity;
  union {
    rfid_service_field_t field;
    rfid_file_raw_progress_t raw;
    rfid_file_problem_t file_problem;
  };
  // First window eligible for the latest accepted Tune adjustment. Zero means no adjustment.
  uint16_t adjustment_window;
  uint32_t pulses;
  esp_err_t error;
  esp_err_t cleanup_error;
  rfid_protocol_record_t record;
  union {
    rfid_file_page_t files;
    rfid_file_paths_t paths;
    rfid_file_favorites_t favorites;
    char report[RFID_PROTOCOL_REPORT_SIZE];
  };
} rfid_service_snapshot_t;

typedef struct {
  rfid_protocol_id_t reader;
  const char *folder; // NULL selects the original files-only list.
  const char *after;  // Exclusive cursor for List, exact basename for Locate.
  const char *query;
  rfid_file_favorite_query_t favorite;
  bool is_archive;
} rfid_service_selection_t;

static inline uint8_t rfid_service_history_size(const rfid_service_read_activity_t *activity) {
  return activity->event_count < RFID_READ_HISTORY_SIZE ? (uint8_t)activity->event_count
                                                        : RFID_READ_HISTORY_SIZE;
}

static inline const char *rfid_service_event_label(uint8_t event) {
  static const char *const labels[RFID_READ_EVENT_COUNT] = {"Unknown",
                                                            "ASK started",
                                                            "PSK started",
                                                            "Signal detected",
                                                            "Signal ended",
                                                            "Confirming",
                                                            "Confirmation ended",
                                                            "Read complete"};
  return labels[event < RFID_READ_EVENT_COUNT ? event : RFID_READ_EVENT_NONE];
}

static inline bool rfid_service_opens_record(rfid_operation_t operation) {
  return operation == RFID_OPERATION_LOAD || operation == RFID_OPERATION_EDIT;
}

static inline bool rfid_service_file_problem_valid(const rfid_service_snapshot_t *status) {
  const rfid_file_problem_t *problem = &status->file_problem;
  if (status->pulses || status->read_flags || status->report[0])
    return false;
  if (!problem->code)
    return !problem->line;
  if (status->stage != RFID_STAGE_FAILED || status->has_record || status->record.length ||
      problem->line > RFID_FILE_TEXT_MAX)
    return false;
  switch (problem->code) {
    case RFID_FILE_PROBLEM_LEGACY:
    case RFID_FILE_PROBLEM_VERSION:
    case RFID_FILE_PROBLEM_PROTOCOL:
      return problem->line && status->error == ESP_ERR_NOT_SUPPORTED;
    case RFID_FILE_PROBLEM_EDIT_PROTOCOL:
      return status->operation == RFID_OPERATION_EDIT && problem->line &&
             status->error == ESP_ERR_INVALID_ARG;
    case RFID_FILE_PROBLEM_SYNTAX:
      return status->error == ESP_ERR_INVALID_RESPONSE;
    case RFID_FILE_PROBLEM_LENGTH:
    case RFID_FILE_PROBLEM_LEGACY_LENGTH:
    case RFID_FILE_PROBLEM_NUL:
      return problem->line && status->error == ESP_ERR_INVALID_RESPONSE;
    default:
      return false;
  }
}

static inline bool rfid_service_is_raw_analysis(rfid_operation_t operation) {
  return operation == RFID_OPERATION_RAW_ANALYZE || operation == RFID_OPERATION_RAW_PAIR;
}

static inline bool rfid_service_is_raw_radio(rfid_operation_t operation) {
  return operation == RFID_OPERATION_RAW_CAPTURE || operation == RFID_OPERATION_RAW_EMULATE;
}

static inline bool rfid_service_is_raw(rfid_operation_t operation) {
  return operation == RFID_OPERATION_RAW_LIST || operation == RFID_OPERATION_RAW_LOCATE ||
         rfid_service_is_raw_analysis(operation);
}

static inline bool rfid_service_is_location(rfid_operation_t operation) {
  return operation == RFID_OPERATION_LOCATE || operation == RFID_OPERATION_RAW_LOCATE;
}

static inline bool rfid_service_is_file_report(rfid_operation_t operation) {
  return rfid_service_is_raw_analysis(operation) || operation == RFID_OPERATION_FILE_INFO;
}

static inline bool rfid_service_allows_archive(rfid_operation_t operation) {
  return operation == RFID_OPERATION_SEARCH || rfid_service_is_file_report(operation) ||
         operation == RFID_OPERATION_RAW_CAPTURE || operation == RFID_OPERATION_RAW_EMULATE;
}

static inline bool rfid_service_can_inspect_file(const rfid_service_snapshot_t *status) {
  return status && status->ticket && status->stage == RFID_STAGE_FAILED && !status->active &&
         !status->cleanup_error &&
         (rfid_service_opens_record(status->operation) ||
          status->operation == RFID_OPERATION_RAW_ANALYZE ||
          (status->operation == RFID_OPERATION_RAW_PAIR &&
           status->raw.part != RFID_RAW_PART_NONE)) &&
         (status->error == ESP_ERR_NOT_SUPPORTED || status->error == ESP_ERR_INVALID_RESPONSE ||
          status->error == ESP_ERR_INVALID_SIZE ||
          (status->operation == RFID_OPERATION_EDIT && status->error == ESP_ERR_INVALID_ARG &&
           status->file_problem.code == RFID_FILE_PROBLEM_EDIT_PROTOCOL &&
           rfid_service_file_problem_valid(status)));
}

static inline bool rfid_service_is_raw_change(rfid_operation_t operation) {
  return operation == RFID_OPERATION_RAW_RENAME || operation == RFID_OPERATION_RAW_DELETE;
}

static inline bool rfid_service_is_organization(rfid_operation_t operation) {
  return operation == RFID_OPERATION_CREATE_FOLDER || operation == RFID_OPERATION_MOVE ||
         rfid_service_is_raw_change(operation);
}

static inline bool rfid_service_requires_folder_version(rfid_operation_t operation) {
  return operation == RFID_OPERATION_LOCATE || rfid_service_is_raw(operation) ||
         operation == RFID_OPERATION_FILE_INFO || operation == RFID_OPERATION_SEARCH ||
         rfid_service_is_organization(operation) || operation == RFID_OPERATION_FAVORITES;
}

static inline bool rfid_service_is_listing(rfid_operation_t operation) {
  return operation == RFID_OPERATION_LIST || rfid_service_is_location(operation) ||
         operation == RFID_OPERATION_RAW_LIST;
}

/* Scoped storage requests share one validation contract across transports and local callers. */
static inline bool rfid_service_file_request_valid(const rfid_service_request_t *request) {
  rfid_operation_t operation = request->operation;
  if (request->is_archive &&
      (!rfid_service_allows_archive(operation) || !rfid_text_folder_is_writable(request->folder)))
    return false;
  if (request->protocol != RFID_PROTOCOL_AUTO || request->timeout_ms || request->record.length ||
      request->target != RFID_PROGRAM_T5577 ||
      request->include_folders != rfid_service_is_listing(operation) ||
      (request->destination[0] && operation != RFID_OPERATION_SEARCH &&
       operation != RFID_OPERATION_MOVE && operation != RFID_OPERATION_RAW_RENAME))
    return false;
  switch (operation) {
    case RFID_OPERATION_LOCATE:
    case RFID_OPERATION_RAW_LOCATE:
      return request->name[0] != 0;
    case RFID_OPERATION_RAW_LIST:
      return true;
    case RFID_OPERATION_RAW_ANALYZE:
      return rfid_text_raw_name_is_valid(request->name);
    case RFID_OPERATION_RAW_PAIR:
      return rfid_text_raw_part(request->name) != RFID_RAW_PART_NONE;
    case RFID_OPERATION_FILE_INFO:
      return rfid_text_file_is_valid(request->name);
    case RFID_OPERATION_SEARCH:
      return rfid_text_search_is_valid(request->query, request->folder, request->name);
    case RFID_OPERATION_CREATE_FOLDER:
      return !request->name[0] && request->folder[0] &&
             rfid_text_folder_is_writable(request->folder);
    case RFID_OPERATION_MOVE:
      return rfid_text_move_is_valid(request->folder, request->name, request->destination);
    case RFID_OPERATION_RAW_RENAME:
      return rfid_text_raw_rename_is_valid(request->folder, request->name, request->destination);
    case RFID_OPERATION_RAW_DELETE:
      return rfid_text_folder_is_writable(request->folder) &&
             rfid_text_raw_name_is_valid(request->name);
    case RFID_OPERATION_FAVORITES:
      return rfid_text_favorite_query_is_valid(&request->favorite, request->folder, request->name);
    default:
      return false;
  }
}

static inline bool rfid_service_page_matches(rfid_operation_t operation,
                                             const rfid_file_page_t *page,
                                             const char *folder,
                                             const char *name) {
  if (operation == RFID_OPERATION_LOCATE)
    return rfid_text_location_is_valid(page, folder, name);
  if (operation == RFID_OPERATION_RAW_LOCATE)
    return rfid_text_raw_location_is_valid(page, folder, name);
  if (operation == RFID_OPERATION_RAW_LIST)
    return rfid_text_raw_page_is_valid(page, folder, name);
  return operation == RFID_OPERATION_LIST && rfid_text_page_is_valid(page, folder, name);
}

static inline bool rfid_service_is_measurement(rfid_operation_t operation) {
  return operation == RFID_OPERATION_FIELD || operation == RFID_OPERATION_TUNE;
}

static inline bool rfid_service_field_valid(const rfid_service_field_t *field, bool is_tuning) {
  if (!field || field->windows > RFID_SERVICE_MAX_MS / RFID_FIELD_SAMPLE_MS)
    return false;
  if (!field->windows && (field->measured_hz || field->data_edges))
    return false;
  if (!is_tuning || !field->windows) {
    return !field->drive.frequency_hz && !field->drive.duty_permille &&
           !field->timer.frequency_hz && !field->timer.duty_permille &&
           field->has_carrier == lf_rfid_external_field_present(field->measured_hz);
  }
  uint16_t duty = field->drive.duty_permille;
  if (!lf_rfid_drive_valid(field->drive.frequency_hz, duty))
    return false;
  uint16_t ticks = lf_rfid_timer_high_ticks(duty);
  return lf_rfid_timer_frequency_matches(field->drive.frequency_hz, field->timer.frequency_hz) &&
         field->timer.duty_permille == lf_rfid_timer_duty_permille(ticks) &&
         field->has_carrier == lf_rfid_in_drive_band(field->measured_hz);
}

static inline bool rfid_service_adjustment_pending(const rfid_service_snapshot_t *status) {
  return status->operation == RFID_OPERATION_TUNE &&
         status->adjustment_window > status->field.windows;
}

static inline bool rfid_service_uses_radio(rfid_operation_t operation) {
  return operation == RFID_OPERATION_READ || operation == RFID_OPERATION_EMULATE ||
         operation == RFID_OPERATION_WRITE || operation == RFID_OPERATION_SIGNAL ||
         operation == RFID_OPERATION_CONFIG || rfid_service_is_measurement(operation) ||
         rfid_service_is_raw_radio(operation) || operation == RFID_OPERATION_EM4305_READ ||
         operation == RFID_OPERATION_EM4305_WRITE;
}

static inline bool rfid_service_has_report(rfid_operation_t operation) {
  return operation == RFID_OPERATION_INFO || operation == RFID_OPERATION_SIGNAL ||
         operation == RFID_OPERATION_LAYOUT || operation == RFID_OPERATION_CONFIG ||
         operation == RFID_OPERATION_EM4305_READ || operation == RFID_OPERATION_EM4305_WRITE ||
         rfid_service_is_file_report(operation) || rfid_service_is_measurement(operation);
}

/* Stop must be able to confirm release even if the result payload is unusable. */
static inline bool rfid_service_lifecycle_valid(uint32_t ticket,
                                                rfid_operation_t operation,
                                                const rfid_service_snapshot_t *status) {
  if (!ticket || !status || status->ticket != ticket || status->operation != operation ||
      (unsigned)operation >= RFID_OPERATION_COUNT || status->stage <= RFID_STAGE_IDLE ||
      status->stage >= RFID_STAGE_COUNT)
    return false;
  rfid_stage_t stage = status->stage;
  if (status->active != (stage < RFID_STAGE_DONE) ||
      (status->cleanup_error && stage != RFID_STAGE_STOPPING))
    return false;
  if (stage == RFID_STAGE_READING) {
    return operation == RFID_OPERATION_READ || operation == RFID_OPERATION_SIGNAL ||
           operation == RFID_OPERATION_CONFIG || rfid_service_is_measurement(operation) ||
           operation == RFID_OPERATION_RAW_CAPTURE || operation == RFID_OPERATION_EM4305_READ ||
           operation == RFID_OPERATION_EM4305_WRITE;
  }
  if (stage == RFID_STAGE_EMULATING) {
    return operation == RFID_OPERATION_EMULATE || operation == RFID_OPERATION_RAW_EMULATE;
  }
  if (stage == RFID_STAGE_WRITING || stage == RFID_STAGE_VERIFYING) {
    return operation == RFID_OPERATION_WRITE || operation == RFID_OPERATION_EM4305_WRITE;
  }
  return true;
}

static inline bool rfid_service_raw_progress_valid(const rfid_service_snapshot_t *status) {
  const rfid_file_raw_progress_t *raw = &status->raw;
  const uint32_t header = RFID_FILE_RAW_HEADER_SIZE;
  const uint32_t body = header + sizeof(uint32_t);
  if (raw->size > RFID_FILE_RAW_MAX || raw->offset > raw->size)
    return false;
  if (status->operation == RFID_OPERATION_RAW_PAIR) {
    if ((unsigned)raw->part >= RFID_RAW_PART_COUNT ||
        (raw->size && raw->part == RFID_RAW_PART_NONE) ||
        (raw->part && !raw->size && status->stage != RFID_STAGE_FAILED) ||
        (status->stage == RFID_STAGE_DONE && raw->part != RFID_RAW_PART_PSK))
      return false;
  } else if (raw->part) {
    return false;
  }
  if (raw->issue == RFID_RAW_ISSUE_NONE) {
    if (status->stage == RFID_STAGE_DONE) {
      return raw->size >= header + RFID_FILE_RAW_MIN_BLOCK_SIZE && raw->offset == raw->size;
    }
    return !raw->size ||
           (status->stage == RFID_STAGE_STARTING && raw->offset >= body && raw->offset < raw->size);
  }
  if (status->stage != RFID_STAGE_FAILED || !raw->size ||
      status->error !=
          (raw->issue == RFID_RAW_ISSUE_VERSION ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_INVALID_RESPONSE))
    return false;
  if (raw->issue == RFID_RAW_ISSUE_SHORT_HEADER)
    return raw->size < header && raw->offset == raw->size;
  if (raw->size < header)
    return false;
  if (raw->issue >= RFID_RAW_ISSUE_SIGNATURE && raw->issue <= RFID_RAW_ISSUE_BLOCK_LIMIT)
    return raw->offset == (raw->issue - RFID_RAW_ISSUE_SIGNATURE) * sizeof(uint32_t);
  switch (raw->issue) {
    case RFID_RAW_ISSUE_MISSING_BODY:
      return raw->size == header && raw->offset == header;
    case RFID_RAW_ISSUE_SHORT_LENGTH:
      return raw->size > header && raw->offset == raw->size;
    case RFID_RAW_ISSUE_BLOCK_LENGTH:
      return raw->offset >= header && raw->size - raw->offset >= sizeof(uint32_t);
    case RFID_RAW_ISSUE_SHORT_BLOCK:
      return raw->size >= body && raw->offset == raw->size;
    case RFID_RAW_ISSUE_OVERFLOW:
      return raw->offset >= body + sizeof(uint32_t) && raw->offset < raw->size;
    case RFID_RAW_ISSUE_ENCODING:
      return raw->offset > body && raw->offset < raw->size;
    case RFID_RAW_ISSUE_SHORT_COUNTER:
    case RFID_RAW_ISSUE_SHORT_PAIR:
      return raw->offset > body;
    default:
      return false;
  }
}

/* Validate a result against the selection admitted with its ticket. */
static inline bool rfid_service_status_matches(uint32_t ticket,
                                               rfid_operation_t operation,
                                               const rfid_service_selection_t *selection,
                                               const rfid_service_snapshot_t *status) {
  if (!selection || !rfid_service_lifecycle_valid(ticket, operation, status) ||
      (selection->is_archive && !rfid_service_allows_archive(operation)))
    return false;
  rfid_protocol_id_t reader = selection->reader;
  rfid_stage_t stage = status->stage;
  if (operation == RFID_OPERATION_FAVORITES) {
    const rfid_file_favorites_t *favorites = &status->favorites;
    if (reader != RFID_PROTOCOL_AUTO || status->pulses || status->read_flags ||
        status->record.length || status->has_record ||
        !rfid_text_favorite_query_is_valid(
            &selection->favorite, selection->folder, selection->after))
      return false;
    if (stage != RFID_STAGE_DONE &&
        (favorites->action || favorites->position || favorites->total || favorites->paths.count ||
         favorites->paths.has_more || favorites->paths.entries[0].name[0] ||
         favorites->paths.entries[0].folder[0]))
      return false;
  }
  if (operation == RFID_OPERATION_SEARCH) {
    if (!rfid_text_search_is_valid(selection->query, selection->folder, selection->after) ||
        (selection->is_archive && !rfid_text_folder_is_writable(selection->folder)) ||
        reader != RFID_PROTOCOL_AUTO || status->pulses || status->read_flags ||
        status->record.length || status->has_record)
      return false;
    if (stage != RFID_STAGE_DONE &&
        (status->paths.count || status->paths.has_more || status->paths.entries[0].name[0] ||
         status->paths.entries[0].folder[0]))
      return false;
  }
  if ((rfid_service_is_raw(operation) || operation == RFID_OPERATION_FILE_INFO) &&
      (reader != RFID_PROTOCOL_AUTO || status->pulses || status->read_flags ||
       status->record.length || (stage != RFID_STAGE_DONE && status->report[0])))
    return false;
  if (rfid_service_opens_record(operation) && !rfid_service_file_problem_valid(status))
    return false;
  if (rfid_service_is_raw_analysis(operation) && !rfid_service_raw_progress_valid(status))
    return false;
  if ((operation == RFID_OPERATION_PREPARE || rfid_service_is_organization(operation)) &&
      (status->pulses || status->read_flags || status->files.count || status->files.has_more ||
       status->files.position || status->files.cursor[0] || status->record.length ||
       status->report[0]))
    return false;
  if (rfid_service_is_location(operation)) {
    if (reader != RFID_PROTOCOL_AUTO || !selection->folder || !selection->after ||
        !selection->after[0] || status->pulses || status->read_flags || status->record.length) {
      return false;
    }
    if (stage != RFID_STAGE_DONE &&
        (status->files.count || status->files.has_more || status->files.position ||
         status->files.cursor[0] || status->files.names[0][0]))
      return false;
  }
  if (rfid_service_is_measurement(operation) &&
      (status->pulses || status->read_flags ||
       (stage == RFID_STAGE_STARTING && status->field.windows) ||
       (stage == RFID_STAGE_DONE && !status->field.windows) ||
       !rfid_service_field_valid(&status->field, operation == RFID_OPERATION_TUNE))) {
    return false;
  }
  if (status->adjustment_window &&
      (operation != RFID_OPERATION_TUNE || stage == RFID_STAGE_STARTING ||
       status->adjustment_window < RFID_TUNE_WINDOW_LEAD ||
       status->adjustment_window > status->field.windows + RFID_TUNE_WINDOW_LEAD ||
       (stage == RFID_STAGE_DONE && status->adjustment_window > status->field.windows + 1U) ||
       status->adjustment_window > RFID_SERVICE_MAX_MS / RFID_FIELD_SAMPLE_MS)) {
    return false;
  }
  bool is_write = operation == RFID_OPERATION_WRITE || operation == RFID_OPERATION_EM4305_WRITE;
  bool needs_record = operation == RFID_OPERATION_WRITE || operation == RFID_OPERATION_READ ||
                      operation == RFID_OPERATION_LOAD;
  if ((stage != RFID_STAGE_STOPPING && (status->error != ESP_OK) != (stage == RFID_STAGE_FAILED)) ||
      (status->write_submitted && (!is_write || stage < RFID_STAGE_WRITING)) ||
      ((stage == RFID_STAGE_WRITING || stage == RFID_STAGE_VERIFYING) &&
       !status->write_submitted) ||
      (stage == RFID_STAGE_DONE && needs_record != status->has_record))
    return false;
  if (stage == RFID_STAGE_DONE) {
    if (operation == RFID_OPERATION_FAVORITES) {
      return rfid_text_favorites_are_valid(
          &status->favorites, &selection->favorite, selection->folder, selection->after);
    }
    if (operation == RFID_OPERATION_SEARCH) {
      return rfid_text_results_are_valid(&status->paths,
                                         selection->query,
                                         selection->folder,
                                         selection->after,
                                         selection->is_archive);
    }
    if (rfid_service_is_listing(operation)) {
      return rfid_service_page_matches(
          operation, &status->files, selection->folder, selection->after);
    }
    if (rfid_service_has_report(operation))
      return rfid_text_report_is_valid(status->report);
  }
  if (!status->has_record)
    return true;
  // A readback during teardown or after a failed write is diagnostic only.
  if (is_write) {
    if (!status->write_submitted || stage < RFID_STAGE_STOPPING || stage == RFID_STAGE_CANCELLED) {
      return false;
    }
  } else if (stage != RFID_STAGE_DONE) {
    return false;
  }
  if (rfid_protocol_validate(&status->record) != ESP_OK)
    return false;
  if (operation != RFID_OPERATION_READ || reader == RFID_PROTOCOL_AUTO)
    return true;
  const rfid_protocol_info_t *info = rfid_protocol_info(status->record.protocol);
  if (reader == RFID_PROTOCOL_ASK)
    return info && info->has_ask;
  if (reader == RFID_PROTOCOL_PSK)
    return info && info->has_psk;
  return reader == status->record.protocol;
}

/* For operations without a folder or pagination cursor. */
static inline bool rfid_service_status_valid(uint32_t ticket,
                                             rfid_operation_t operation,
                                             rfid_protocol_id_t reader,
                                             const rfid_service_snapshot_t *status) {
  const rfid_service_selection_t selection = {.reader = reader};
  return rfid_service_status_matches(ticket, operation, &selection, status);
}

/* This suggestion contains no record data and does not reserve or create a file. */
esp_err_t rfid_service_suggest_name(rfid_protocol_id_t protocol, char *out_name, size_t capacity);
/* Date styles require a synchronized Highboy clock and use its display time zone. */
esp_err_t rfid_service_suggest_name_style(rfid_protocol_id_t protocol,
                                          rfid_name_style_t style,
                                          char *out_name,
                                          size_t capacity);
bool rfid_service_is_active(void);
// Called only after power-off is committed. Refuse new jobs until reboot.
// Poll while ESP_ERR_NOT_FINISHED. Failed hardware shutdown can be retried.
esp_err_t rfid_service_shutdown(void);
esp_err_t rfid_service_start(const rfid_service_request_t *request, uint32_t *out_ticket);
esp_err_t rfid_service_status(uint32_t ticket, rfid_service_snapshot_t *out_status);
// Check adjustment_window before comparing the latest completed sample to an accepted request.
esp_err_t
rfid_service_adjust(rfid_client_t client, uint32_t ticket, const rfid_service_drive_t *drive);
/* Nonblocking cancellation. During failed cleanup this explicitly retries release. */
esp_err_t rfid_service_stop(uint32_t ticket);
/* Close a consumer. Stop its job if active and discard its result after cleanup. */
esp_err_t rfid_service_detach(uint32_t ticket);

#ifdef __cplusplus
}
#endif
#endif
