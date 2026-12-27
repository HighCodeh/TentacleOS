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

#include "host_link_rfid.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"

#include "host_link.h"
#include "rfid_service.h"
#include "rfid_timing.h"
#include "spi_protocol.h"

#define VERSION                  1U
#define CATALOG_WITH_LABELS      2U
#define FOLDER_VERSION           2U
#define ARCHIVE_VERSION          3U
#define ARCHIVE_ROOT_ID          1U
#define POLL_EXTENDED_VERSION    2U
#define POLL_BRIEF_VERSION       3U
#define POLL_EVENTS_VERSION      4U
#define POLL_SUMMARY_VERSION     5U
#define POLL_TUNE_VERSION        6U
#define POLL_ISO_VERSION         7U
#define POLL_RAW_VERSION         8U
#define POLL_FILE_VERSION        9U
#define FILE_PROBLEM_BYTES       (1U + sizeof(uint16_t))
#define EVENT_COUNT_BYTES        4U
#define EVENTS_PER_INDICATION    2ULL
#define READ_ACTIVITY_BYTES      8U
#define READ_ASK_OFFSET          4U
#define READ_PSK_OFFSET          5U
#define READ_CANDIDATES_OFFSET   6U
#define READ_MODE_OFFSET         7U
#define CATALOG_ENTRY_BYTES      4U
#define START_HEADER             12U
#define SUGGEST_HEADER           2U
#define SUGGEST_STYLE_VERSION    2U
#define SUGGEST_STYLE_HEADER     3U
#define STATUS_HEADER            24U
#define FAVORITE_REQUEST_BYTES   2U
#define FAVORITE_RESPONSE_PREFIX 3U
#define TICKET_BYTES             4U
#define REPORT_LENGTH_BYTES      2U
#define RAW_PROGRESS_BYTES       (sizeof(uint32_t) * 2U + 1U)
#define RAW_PAIR_PROGRESS_BYTES  (RAW_PROGRESS_BYTES + 1U)
#define DRIVE_BYTES              6U
#define TIMER_HEADER_BYTES       2U
#define TIMER_REQUEST_BYTES      (TIMER_HEADER_BYTES + DRIVE_BYTES)
#define TIMER_DIVIDER_OFFSET     (TIMER_REQUEST_BYTES + DRIVE_BYTES * 2U)
#define TIMER_HIGH_OFFSET        (TIMER_DIVIDER_OFFSET + sizeof(uint16_t))
#define TIMER_RESPONSE_BYTES     (TIMER_HIGH_OFFSET + sizeof(uint16_t))
#define FIELD_BYTES              20U
#define FIELD_MEASURED_OFFSET    4U
#define FIELD_EDGES_OFFSET       8U
#define FIELD_DUTY_OFFSET        12U
#define FIELD_WINDOWS_OFFSET     14U
#define FIELD_PRESENT_OFFSET     16U
#define FIELD_ADJUSTMENT_OFFSET  18U
#define FREQUENCY_BYTES          4U
#define BYTE_SHIFT               8U
#define MAX_RESPONSE \
  (STATUS_HEADER + RFID_PROTOCOL_DATA_MAX + RFID_FILE_PAGE_SIZE * RFID_FILE_NAME_SIZE)
#define LOCATION_PREFIX (sizeof(uint16_t) + RFID_FILE_NAME_SIZE)
#define MAX_LOCATION_RESPONSE \
  (STATUS_HEADER + LOCATION_PREFIX + RFID_FILE_PAGE_SIZE * RFID_FILE_NAME_SIZE)

_Static_assert(MAX_RESPONSE >= STATUS_HEADER + FIELD_BYTES + DRIVE_BYTES + REPORT_LENGTH_BYTES +
                                   RFID_PROTOCOL_REPORT_SIZE,
               "RFID report exceeds status capacity");

_Static_assert(MAX_RESPONSE >= STATUS_HEADER + RFID_PROTOCOL_DATA_MAX + RFID_PROTOCOL_BRIEF_SIZE +
                                   FILE_PROBLEM_BYTES,
               "RFID file diagnostics exceed status capacity");

_Static_assert(MAX_RESPONSE >= STATUS_HEADER + RAW_PAIR_PROGRESS_BYTES + REPORT_LENGTH_BYTES +
                                   RFID_PROTOCOL_REPORT_SIZE,
               "RAW progress exceeds status capacity");

_Static_assert(MAX_RESPONSE >= STATUS_HEADER + FAVORITE_RESPONSE_PREFIX +
                                   RFID_FILE_PATH_PAGE_SIZE * RFID_FILE_NAME_SIZE * 2U,
               "RFID path page exceeds status capacity");

_Static_assert(MAX_RESPONSE >= STATUS_HEADER + RFID_PROTOCOL_DATA_MAX + READ_ACTIVITY_BYTES +
                                   RFID_PROTOCOL_BRIEF_SIZE + EVENT_COUNT_BYTES +
                                   RFID_READ_HISTORY_SIZE,
               "RFID read history exceeds status capacity");

static const char *TAG = "HOST_RFID";
static uint32_t s_ticket;
static rfid_operation_t s_operation;
static rfid_service_selection_t s_selection;
EXT_RAM_BSS_ATTR static char s_folder[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_after[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_query[RFID_FILE_NAME_SIZE];
static bool s_is_valid;

static void clear_selection(void);
static uint32_t read_u32(const uint8_t *bytes);
static rfid_service_drive_t read_drive(const uint8_t *bytes);
static void write_u16(uint8_t *bytes, uint16_t value);
static void write_u32(uint8_t *bytes, uint32_t value);
static uint8_t map_error(esp_err_t error);
static uint8_t status_response(host_rf_request_t *request, uint8_t version);

void host_rfid_disconnect(void) {
  if (s_is_valid)
    (void)rfid_service_detach(s_ticket);
  clear_selection();
  s_is_valid = false;
}

uint8_t host_rfid_handle(host_rf_request_t *request) {
  if (request == NULL || request->out == NULL || (request->length && request->payload == NULL)) {
    return SPI_STATUS_INVALID_ARG;
  }
  request->out_length = 0;
  const uint8_t *input = request->payload;
  if (request->command == SPI_ID_RFID_CATALOG) {
    bool labels = request->length == 1 && input[0] == CATALOG_WITH_LABELS;
    if ((request->length && !labels) ||
        request->capacity <
            2U + RFID_PROTOCOL_COUNT * (CATALOG_ENTRY_BYTES + RFID_PROTOCOL_NAME_MAX)) {
      return SPI_STATUS_INVALID_ARG;
    }
    size_t offset = 0;
    request->out[offset++] = labels ? CATALOG_WITH_LABELS : VERSION;
    request->out[offset++] = RFID_PROTOCOL_COUNT;
    for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
      const rfid_protocol_info_t *info = rfid_protocol_info(id);
      size_t length = strlen(info->name);
      char label[RFID_PROTOCOL_LABEL_SIZE];
      size_t display_length = 0;
      if (labels) {
        if (rfid_protocol_label(id, label, sizeof(label)) != ESP_OK)
          return SPI_STATUS_ERROR;
        if (strcmp(label, info->name))
          display_length = strlen(label);
      }
      if (offset + CATALOG_ENTRY_BYTES + length + labels + display_length > request->capacity) {
        return SPI_STATUS_INVALID_ARG;
      }
      request->out[offset++] = id;
      request->out[offset++] = info->data_size;
      request->out[offset++] = info->has_ask | (info->has_psk << 1U);
      request->out[offset++] = length;
      memcpy(request->out + offset, info->name, length);
      offset += length;
      if (labels) {
        request->out[offset++] = (uint8_t)display_length;
        if (display_length)
          memcpy(request->out + offset, label, display_length);
        offset += display_length;
      }
    }
    request->out_length = offset;
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_RFID_TIMER) {
    if (request->length != TIMER_REQUEST_BYTES || request->capacity < TIMER_RESPONSE_BYTES ||
        input[0] != VERSION || input[1] >= RFID_TIMING_COUNT) {
      return SPI_STATUS_INVALID_ARG;
    }
    rfid_service_drive_t pair = read_drive(input + TIMER_HEADER_BYTES);
    rfid_timing_t preview;
    esp_err_t error = rfid_timing_preview(
        (rfid_timing_units_t)input[1], pair.frequency_hz, pair.duty_permille, &preview);
    if (error != ESP_OK)
      return map_error(error);
    uint8_t *target = request->out + TIMER_REQUEST_BYTES;
    uint8_t *timer = target + DRIVE_BYTES;
    memmove(request->out, input, TIMER_REQUEST_BYTES);
    write_u32(target, preview.target.frequency_hz);
    write_u16(target + FREQUENCY_BYTES, preview.target.duty_permille);
    write_u32(timer, preview.timer.frequency_hz);
    write_u16(timer + FREQUENCY_BYTES, preview.timer.duty_permille);
    write_u16(request->out + TIMER_DIVIDER_OFFSET, preview.divider_q8);
    write_u16(request->out + TIMER_HIGH_OFFSET, preview.high_ticks);
    request->out_length = TIMER_RESPONSE_BYTES;
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_RFID_SUGGEST) {
    bool is_styled = request->length == SUGGEST_STYLE_HEADER && input[0] == SUGGEST_STYLE_VERSION;
    if ((!is_styled && (request->length != SUGGEST_HEADER || input[0] != VERSION)) ||
        input[1] >= RFID_PROTOCOL_COUNT ||
        (is_styled && (!input[2] || input[2] >= RFID_NAME_COUNT))) {
      return SPI_STATUS_INVALID_ARG;
    }
    char name[RFID_FILE_NAME_SIZE];
    esp_err_t error = is_styled
                          ? rfid_service_suggest_name_style(input[1], input[2], name, sizeof(name))
                          : rfid_service_suggest_name(input[1], name, sizeof(name));
    if (error != ESP_OK)
      return map_error(error);
    size_t length = strlen(name);
    if (request->capacity < request->length + length)
      return SPI_STATUS_INVALID_ARG;
    memmove(request->out, input, request->length);
    memcpy(request->out + request->length, name, length);
    request->out_length = request->length + length;
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_RFID_START) {
    if (request->length < START_HEADER || request->capacity < TICKET_BYTES) {
      return SPI_STATUS_INVALID_ARG;
    }
    bool is_archive = input[0] == ARCHIVE_VERSION;
    bool scoped = input[0] == FOLDER_VERSION || is_archive;
    if ((!scoped && (input[0] != VERSION || input[10])) || input[1] >= RFID_OPERATION_COUNT ||
        input[3] >= RFID_PROGRAM_COUNT || input[9] >= RFID_FILE_NAME_SIZE ||
        input[10] >= RFID_FILE_NAME_SIZE || input[11] != (is_archive ? ARCHIVE_ROOT_ID : 0) ||
        request->length != START_HEADER + input[8] + input[9] + input[10]) {
      return SPI_STATUS_INVALID_ARG;
    }
    rfid_operation_t operation = input[1];
    if (is_archive && !rfid_service_allows_archive(operation))
      return SPI_STATUS_INVALID_ARG;
    bool is_rename = operation == RFID_OPERATION_RENAME || operation == RFID_OPERATION_RAW_RENAME;
    bool is_search = operation == RFID_OPERATION_SEARCH;
    bool is_move = operation == RFID_OPERATION_MOVE;
    bool is_favorites = operation == RFID_OPERATION_FAVORITES;
    bool uses_text = is_rename || is_search || is_move;
    bool needs_scope = rfid_service_requires_folder_version(operation);
    bool is_signal = operation == RFID_OPERATION_SIGNAL;
    bool is_tune = operation == RFID_OPERATION_TUNE;
    bool is_raw_capture = operation == RFID_OPERATION_RAW_CAPTURE;
    bool is_raw_emulate = operation == RFID_OPERATION_RAW_EMULATE;
    bool is_em4305_read = operation == RFID_OPERATION_EM4305_READ;
    bool is_em4305_write = operation == RFID_OPERATION_EM4305_WRITE;
    bool is_memory = is_em4305_read || is_em4305_write;
    bool is_group = input[2] == RFID_PROTOCOL_ASK || input[2] == RFID_PROTOCOL_PSK;
    bool needs_data = operation == RFID_OPERATION_SAVE || operation == RFID_OPERATION_EMULATE ||
                      operation == RFID_OPERATION_WRITE || operation == RFID_OPERATION_EDIT ||
                      operation == RFID_OPERATION_INFO || is_memory;
    bool needs_name = operation == RFID_OPERATION_SAVE || operation == RFID_OPERATION_LOAD ||
                      operation == RFID_OPERATION_DELETE || operation == RFID_OPERATION_EDIT ||
                      is_rename || is_raw_capture || is_raw_emulate;
    if (needs_scope && !scoped)
      return SPI_STATUS_INVALID_ARG;
    bool accepts_root =
        needs_scope || operation == RFID_OPERATION_LIST || is_raw_capture || is_raw_emulate;
    if (scoped && (input[3] || (!accepts_root && (!needs_name || !input[10])))) {
      return SPI_STATUS_INVALID_ARG;
    }
    if (operation == RFID_OPERATION_LAYOUT &&
        (input[2] >= RFID_PROTOCOL_COUNT || input[3] || read_u32(input + 4))) {
      return SPI_STATUS_INVALID_ARG;
    }
    if (operation == RFID_OPERATION_PREPARE &&
        (input[2] != RFID_PROTOCOL_AUTO || input[3] || read_u32(input + 4))) {
      return SPI_STATUS_INVALID_ARG;
    }
    if (operation == RFID_OPERATION_CONFIG &&
        (input[2] != RFID_PROTOCOL_AUTO || read_u32(input + 4)))
      return SPI_STATUS_INVALID_ARG;
    if (is_raw_capture || is_raw_emulate) {
      bool valid_protocol = is_raw_capture
                                ? (input[2] == RFID_PROTOCOL_ASK || input[2] == RFID_PROTOCOL_PSK)
                                : input[2] == RFID_PROTOCOL_AUTO;
      if (!is_archive || !valid_protocol || input[3] || !read_u32(input + 4) || input[8] ||
          input[10])
        return SPI_STATUS_INVALID_ARG;
    }
    if (is_memory) {
      size_t expected = is_em4305_write ? 9U : 5U;
      if (input[2] != RFID_PROTOCOL_AUTO || input[3] != RFID_PROGRAM_EM4305 ||
          !read_u32(input + 4) || input[8] != expected || input[9] || input[10])
        return SPI_STATUS_INVALID_ARG;
    }
    if (rfid_service_is_measurement(operation)) {
      uint32_t duration = read_u32(input + 4);
      if (input[2] != RFID_PROTOCOL_AUTO || input[3] || input[8] != (is_tune ? DRIVE_BYTES : 0) ||
          !duration || duration > RFID_SERVICE_MAX_MS || duration % RFID_FIELD_SAMPLE_MS) {
        return SPI_STATUS_INVALID_ARG;
      }
    }
    if ((is_signal && !is_group) ||
        (is_group && !is_signal && operation != RFID_OPERATION_READ && !is_raw_capture) ||
        (uses_text ? input[8] >= RFID_FILE_NAME_SIZE : input[8] > RFID_PROTOCOL_DATA_MAX) ||
        (is_favorites && input[8] != FAVORITE_REQUEST_BYTES) ||
        (!is_move && !is_favorites && (needs_data || uses_text || is_tune) != (input[8] != 0)) ||
        (!is_signal && !needs_scope && operation != RFID_OPERATION_LIST &&
         needs_name != (input[9] != 0))) {
      return SPI_STATUS_INVALID_ARG;
    }
    rfid_service_request_t query = {.client = RFID_CLIENT_HOST_LINK,
                                    .operation = input[1],
                                    .protocol = input[2],
                                    .target = input[3],
                                    .timeout_ms = read_u32(input + 4),
                                    .is_archive = is_archive};
    if (scoped) {
      query.include_folders = rfid_service_is_listing(operation);
      memcpy(query.folder, input + START_HEADER + input[8] + input[9], input[10]);
      if (memchr(query.folder, 0, input[10]))
        return SPI_STATUS_INVALID_ARG;
    }
    if (is_tune) {
      query.drive = read_drive(input + START_HEADER);
    } else if (is_favorites) {
      query.favorite.action = input[START_HEADER];
      query.favorite.page = input[START_HEADER + 1U];
    } else if (uses_text) {
      memcpy(query.destination, input + START_HEADER, input[8]);
      if (memchr(query.destination, 0, input[8]))
        return SPI_STATUS_INVALID_ARG;
    } else if (needs_data) {
      query.record.protocol = input[2];
      query.record.length = input[8];
      memcpy(query.record.data, input + START_HEADER, input[8]);
    }
    if (is_raw_capture || is_raw_emulate) {
      query.record = (rfid_protocol_record_t){0};
    } else if (is_memory) {
      query.record = (rfid_protocol_record_t){0};
      query.has_password = true;
      query.password = read_u32(input + START_HEADER);
      query.memory_address = input[START_HEADER + sizeof(uint32_t)];
      if (is_em4305_write) {
        query.memory_data = read_u32(input + START_HEADER + sizeof(uint32_t) + 1U);
      }
    }
    memcpy(query.name, input + START_HEADER + input[8], input[9]);
    if (memchr(query.name, 0, input[9]))
      return SPI_STATUS_INVALID_ARG;
    if (needs_scope && !rfid_service_file_request_valid(&query))
      return SPI_STATUS_INVALID_ARG;
    if (!host_link_operations_are_idle())
      return SPI_STATUS_BUSY;
    uint32_t ticket = 0;
    esp_err_t error = rfid_service_start(&query, &ticket);
    if (error != ESP_OK)
      return map_error(error);
    s_ticket = ticket;
    s_operation = query.operation;
    clear_selection();
    s_selection.reader = query.protocol;
    s_selection.favorite = query.favorite;
    s_selection.is_archive = query.is_archive;
    if (is_search) {
      memcpy(s_query, query.query, sizeof(s_query));
      s_selection.query = s_query;
    }
    if (rfid_service_is_listing(query.operation) || is_search || is_favorites) {
      memcpy(s_after, query.name, sizeof(s_after));
      s_selection.after = s_after;
      if (query.include_folders || is_search || is_favorites) {
        memcpy(s_folder, query.folder, sizeof(s_folder));
        s_selection.folder = s_folder;
      }
    }
    s_is_valid = true;
    write_u32(request->out, ticket);
    request->out_length = TICKET_BYTES;
    return SPI_STATUS_OK;
  }
  if (request->command == SPI_ID_RFID_ADJUST) {
    if (!s_is_valid || request->length != TICKET_BYTES + DRIVE_BYTES ||
        request->capacity < TICKET_BYTES || read_u32(input) != s_ticket) {
      return SPI_STATUS_INVALID_ARG;
    }
    rfid_service_drive_t drive = read_drive(input + TICKET_BYTES);
    esp_err_t error = rfid_service_adjust(RFID_CLIENT_HOST_LINK, s_ticket, &drive);
    if (error != ESP_OK)
      return map_error(error);
    write_u32(request->out, s_ticket);
    request->out_length = TICKET_BYTES;
    return SPI_STATUS_OK;
  }
  if (request->command != SPI_ID_RFID_POLL && request->command != SPI_ID_RFID_STOP) {
    return SPI_STATUS_UNSUPPORTED;
  }
  bool is_stop = request->command == SPI_ID_RFID_STOP;
  uint8_t version = VERSION;
  if (!is_stop && request->length == TICKET_BYTES + 1U) {
    version = input[TICKET_BYTES];
    if (version != POLL_EXTENDED_VERSION && version != POLL_BRIEF_VERSION &&
        version != POLL_EVENTS_VERSION && version != POLL_SUMMARY_VERSION &&
        version != POLL_TUNE_VERSION && version != POLL_ISO_VERSION &&
        version != POLL_RAW_VERSION && version != POLL_FILE_VERSION) {
      return SPI_STATUS_INVALID_ARG;
    }
  } else if (request->length != TICKET_BYTES && !(is_stop && !request->length)) {
    return SPI_STATUS_INVALID_ARG;
  }
  if (request->length && (!s_is_valid || read_u32(input) != s_ticket))
    return SPI_STATUS_INVALID_ARG;
  if (is_stop) {
    if (request->capacity < 1U)
      return SPI_STATUS_INVALID_ARG;
    rfid_service_snapshot_t status;
    if (!s_is_valid) {
      request->out[0] = 0;
    } else {
      esp_err_t error = rfid_service_stop(s_ticket);
      if (error == ESP_OK)
        error = rfid_service_status(s_ticket, &status);
      if (error == ESP_ERR_NOT_FOUND) {
        // A retired ticket has no remaining work to cancel.
        clear_selection();
        s_is_valid = false;
        request->out[0] = 0;
      } else {
        if (error != ESP_OK)
          return map_error(error);
        if (!rfid_service_lifecycle_valid(s_ticket, s_operation, &status))
          return SPI_STATUS_ERROR;
        request->out[0] = status.active;
      }
    }
    request->out_length = 1;
    return SPI_STATUS_OK;
  }
  if (!s_is_valid)
    return SPI_STATUS_INVALID_ARG;
  return status_response(request, version);
}

static uint8_t status_response(host_rf_request_t *request, uint8_t version) {
  size_t capacity = rfid_service_is_location(s_operation) ? MAX_LOCATION_RESPONSE : MAX_RESPONSE;
  if (request->capacity < capacity)
    return SPI_STATUS_INVALID_ARG;
  rfid_service_snapshot_t status;
  esp_err_t error = rfid_service_status(s_ticket, &status);
  if (error != ESP_OK)
    return map_error(error);
  bool extended = version != VERSION;
  bool with_problem = version == POLL_FILE_VERSION;
  if (with_problem && !rfid_service_opens_record(status.operation))
    return SPI_STATUS_INVALID_ARG;
  bool with_raw = version == POLL_RAW_VERSION;
  if (with_raw && !rfid_service_is_raw_analysis(status.operation))
    return SPI_STATUS_INVALID_ARG;
  bool with_adjustment = version == POLL_TUNE_VERSION;
  if (with_adjustment && status.operation != RFID_OPERATION_TUNE)
    return SPI_STATUS_INVALID_ARG;
  bool with_summary = version == POLL_SUMMARY_VERSION || version == POLL_ISO_VERSION ||
                      (with_problem && status.operation == RFID_OPERATION_LOAD);
  bool with_events =
      version == POLL_EVENTS_VERSION || (with_summary && status.operation == RFID_OPERATION_READ);
  bool with_brief = version == POLL_BRIEF_VERSION || with_events || with_summary;
  if (extended && !with_raw && !with_problem && status.operation != RFID_OPERATION_READ &&
      (with_events ||
       status.operation != (with_brief ? RFID_OPERATION_LOAD : RFID_OPERATION_TUNE))) {
    return SPI_STATUS_INVALID_ARG;
  }
  if (!rfid_service_status_matches(s_ticket, s_operation, &s_selection, &status)) {
    return SPI_STATUS_ERROR;
  }
  bool has_report = rfid_service_has_report(status.operation);
  uint8_t *out = request->out;
  memset(out, 0, STATUS_HEADER);
  out[0] = version;
  out[1] = status.stage;
  out[2] = status.operation;
  out[3] = status.active | (status.has_record << 1U) | (status.write_submitted << 2U);
  write_u32(out + 4, status.ticket);
  write_u32(out + 8, status.error);
  write_u32(out + 12, status.cleanup_error);
  write_u32(out + 16, status.pulses);
  if (status.has_record) {
    out[20] = status.record.protocol;
  } else if (status.operation == RFID_OPERATION_READ && status.stage == RFID_STAGE_READING) {
    out[20] = status.read_flags;
  }
  out[21] = status.has_record ? status.record.length : 0;
  if (out[21] > RFID_PROTOCOL_DATA_MAX)
    return SPI_STATUS_ERROR;
  if (rfid_service_is_listing(status.operation) && status.stage == RFID_STAGE_DONE) {
    out[22] = status.files.count;
    out[23] = status.files.has_more;
  }
  size_t offset = STATUS_HEADER;
  const rfid_file_paths_t *paths = NULL;
  if (status.stage == RFID_STAGE_DONE) {
    if (status.operation == RFID_OPERATION_SEARCH)
      paths = &status.paths;
    if (status.operation == RFID_OPERATION_FAVORITES) {
      paths = &status.favorites.paths;
      out[offset++] = status.favorites.action;
      out[offset++] = status.favorites.position;
      out[offset++] = status.favorites.total;
    }
    if (paths) {
      out[22] = paths->count;
      out[23] = paths->has_more;
    }
  }
  memcpy(out + offset, status.record.data, out[21]);
  offset += out[21];
  if (extended && status.operation == RFID_OPERATION_READ) {
    const rfid_service_read_activity_t *activity = &status.read_activity;
    uint8_t *summary = out + offset;
    write_u32(summary, activity->signal_starts);
    summary[READ_ASK_OFFSET] = activity->ask_starts;
    summary[READ_PSK_OFFSET] = activity->psk_starts;
    summary[READ_CANDIDATES_OFFSET] = activity->candidate_starts;
    summary[READ_MODE_OFFSET] = activity->last_mode;
    offset += READ_ACTIVITY_BYTES;
  }
  if (with_brief) {
    char brief[RFID_PROTOCOL_BRIEF_SIZE] = {0};
    if (status.has_record) {
      if (version == POLL_ISO_VERSION || with_problem) {
        error = rfid_protocol_display_summary(&status.record, brief, sizeof(brief));
      } else if (with_summary) {
        error = rfid_protocol_summary(&status.record, brief, sizeof(brief));
      } else {
        error = rfid_protocol_brief(&status.record, brief, sizeof(brief));
      }
      if (error != ESP_OK)
        return SPI_STATUS_ERROR;
    }
    size_t length = strnlen(brief, sizeof(brief));
    if (length == sizeof(brief) || (status.has_record && !length))
      return SPI_STATUS_ERROR;
    out[offset++] = (uint8_t)length;
    memcpy(out + offset, brief, length);
    offset += length;
  }
  if (with_problem) {
    out[offset] = (uint8_t)status.file_problem.code;
    write_u16(out + offset + 1U, status.file_problem.line);
    offset += FILE_PROBLEM_BYTES;
  }
  if (with_events) {
    const rfid_service_read_activity_t *activity = &status.read_activity;
    bool done = status.stage == RFID_STAGE_DONE;
    unsigned live =
        !!(status.read_flags & RFID_READ_SIGNAL) + !!(status.read_flags & RFID_READ_CANDIDATE);
    uint64_t indications = (uint64_t)activity->signal_starts + activity->candidate_starts;
    uint64_t total =
        activity->ask_starts + activity->psk_starts + done + indications * EVENTS_PER_INDICATION;
    if (total != (uint64_t)activity->event_count + live)
      return SPI_STATUS_ERROR;
    uint8_t size = rfid_service_history_size(activity);
    for (uint8_t i = 0; i < size; i++) {
      uint8_t event = activity->events[i];
      if (!event || event >= RFID_READ_EVENT_COUNT ||
          (event == RFID_READ_EVENT_DONE) != (done && i + 1 == size))
        return SPI_STATUS_ERROR;
    }
    write_u32(out + offset, activity->event_count);
    offset += EVENT_COUNT_BYTES;
    memcpy(out + offset, activity->events, size);
    offset += size;
  }
  if (rfid_service_is_measurement(status.operation)) {
    const rfid_service_field_t *sample = &status.field;
    uint8_t *field = out + offset;
    memset(field, 0, FIELD_BYTES);
    write_u32(field, sample->drive.frequency_hz);
    write_u32(field + FIELD_MEASURED_OFFSET, sample->measured_hz);
    write_u32(field + FIELD_EDGES_OFFSET, sample->data_edges);
    write_u16(field + FIELD_DUTY_OFFSET, sample->drive.duty_permille);
    write_u16(field + FIELD_WINDOWS_OFFSET, sample->windows);
    field[FIELD_PRESENT_OFFSET] = sample->has_carrier;
    if (with_adjustment)
      write_u16(field + FIELD_ADJUSTMENT_OFFSET, status.adjustment_window);
    offset += FIELD_BYTES;
    if (extended) {
      write_u32(out + offset, sample->timer.frequency_hz);
      write_u16(out + offset + FREQUENCY_BYTES, sample->timer.duty_permille);
      offset += DRIVE_BYTES;
    }
  }
  if (with_raw) {
    write_u32(out + offset, status.raw.size);
    write_u32(out + offset + sizeof(uint32_t), status.raw.offset);
    out[offset + RAW_PROGRESS_BYTES - 1U] = (uint8_t)status.raw.issue;
    offset += RAW_PROGRESS_BYTES;
    if (status.operation == RFID_OPERATION_RAW_PAIR)
      out[offset++] = (uint8_t)status.raw.part;
  }
  if (has_report) {
    size_t length = status.stage == RFID_STAGE_DONE ? strlen(status.report) : 0;
    out[offset++] = (uint8_t)length;
    out[offset++] = (uint8_t)(length >> BYTE_SHIFT);
    memcpy(out + offset, status.report, length);
    offset += length;
  }
  if (rfid_service_is_location(status.operation) && status.stage == RFID_STAGE_DONE) {
    size_t length = strlen(status.files.cursor);
    write_u16(out + offset, status.files.position);
    offset += sizeof(uint16_t);
    out[offset++] = (uint8_t)length;
    memcpy(out + offset, status.files.cursor, length);
    offset += length;
  }
  for (uint8_t index = 0; index < out[22]; index++) {
    if (paths) {
      const rfid_file_path_t *entry = &paths->entries[index];
      size_t length = strlen(entry->folder);
      out[offset++] = length;
      memcpy(out + offset, entry->folder, length);
      offset += length;
      length = strlen(entry->name);
      out[offset++] = length;
      memcpy(out + offset, entry->name, length);
      offset += length;
      continue;
    }
    size_t length = strlen(status.files.names[index]);
    if (status.files.is_folder[index])
      out[20] |= (uint8_t)(1U << index);
    out[offset++] = length;
    memcpy(out + offset, status.files.names[index], length);
    offset += length;
  }
  request->out_length = offset;
  return SPI_STATUS_OK;
}
static void clear_selection(void) {
  memset(s_query, 0, sizeof(s_query));
  memset(s_after, 0, sizeof(s_after));
  memset(s_folder, 0, sizeof(s_folder));
  s_selection = (rfid_service_selection_t){0};
}

static uint32_t read_u32(const uint8_t *bytes) {
  uint32_t value = 0;
  for (size_t index = 0; index < TICKET_BYTES; index++)
    value |= (uint32_t)bytes[index] << (index * BYTE_SHIFT);
  return value;
}
static rfid_service_drive_t read_drive(const uint8_t *bytes) {
  return (rfid_service_drive_t){.frequency_hz = read_u32(bytes),
                                .duty_permille =
                                    bytes[FREQUENCY_BYTES] |
                                    ((uint16_t)bytes[FREQUENCY_BYTES + 1] << BYTE_SHIFT)};
}
static void write_u16(uint8_t *bytes, uint16_t value) {
  bytes[0] = (uint8_t)value;
  bytes[1] = (uint8_t)(value >> BYTE_SHIFT);
}
static void write_u32(uint8_t *bytes, uint32_t value) {
  for (size_t index = 0; index < TICKET_BYTES; index++)
    bytes[index] = value >> (index * BYTE_SHIFT);
}
static uint8_t map_error(esp_err_t error) {
  ESP_LOGD(TAG, "RFID request returned %s", esp_err_to_name(error));
  if (error == ESP_ERR_INVALID_ARG || error == ESP_ERR_INVALID_SIZE)
    return SPI_STATUS_INVALID_ARG;
  if (error == ESP_ERR_INVALID_STATE)
    return SPI_STATUS_BUSY;
  if (error == ESP_ERR_NOT_SUPPORTED)
    return SPI_STATUS_UNSUPPORTED;
  return SPI_STATUS_ERROR;
}
