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

#include "cmd_rfid_native.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"

#include "led_control.h"
#include "lf_rfid.h"
#include "rfid_config.h"
#include "rfid_service.h"
#include "rfid_timing.h"

#define DEFAULT_TIMEOUT_MS 15000U
#define HEX_PER_BYTE       2U
#define NIBBLE_SHIFT       4U
#define DECIMAL_BASE       10U
#define HEX_BASE           16U

static const char *TAG = "CMD_RFID";
static uint32_t s_ticket;
static uint32_t s_reader_timeout_ms;
static rfid_protocol_id_t s_reader;
static bool s_is_browsing;
static rfid_operation_t s_operation;
static rfid_file_favorite_query_t s_favorite;
static const char *const s_favorite_commands[RFID_FAVORITE_COUNT] = {
    "favorites", "pin", "unpin", "fav_up", "fav_down"};
static bool s_unchanged_name;
EXT_RAM_BSS_ATTR static char s_job_folder[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_job_name[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_job_argument[RFID_FILE_NAME_SIZE];

static bool parse_number(const char *text, uint32_t maximum, uint32_t *out_value);
static bool parse_duration(const char *text, uint32_t *out_ms);
static bool parse_hex32(const char *text, uint32_t *out_value);
static bool parse_record(const char *protocol, const char *hex, rfid_protocol_record_t *out_record);
static int status(void);
static int request_stop(void);

bool cmd_rfid_native_report_idle_high(bool is_idle_high) {
  if (!is_idle_high)
    return false;
  ESP_LOGE(TAG, "LF idle check found a high output on GPIO2 or GPIO11");
  led_signal_error();
  puts("LF output high. Check GPIO2 and GPIO11 before retrying.");
  return true;
}

bool cmd_rfid_native_interrupt(void) {
  rfid_service_snapshot_t snapshot;
  if (!s_ticket ||
      (!rfid_service_uses_radio(s_operation) && !rfid_service_is_raw(s_operation) &&
       s_operation != RFID_OPERATION_FILE_INFO && s_operation != RFID_OPERATION_SEARCH &&
       !rfid_service_is_organization(s_operation) && s_operation != RFID_OPERATION_FAVORITES) ||
      rfid_service_status(s_ticket, &snapshot) != ESP_OK || !snapshot.active ||
      !rfid_service_lifecycle_valid(s_ticket, s_operation, &snapshot)) {
    return false;
  }
  request_stop();
  return true;
}

void cmd_rfid_native_help(void) {
  puts(
      "rfid catalog [labels] | scan [PROTOCOL|auto|ask|psk] [ms] | job | stop\n"
      "rfid name [date|date-first|words|words-first] PROTOCOL | read normal|ask|indala|psk [ms]\n"
      "rfid emulate PROTOCOL HEX [ms] | write t5577|em4305 PROTOCOL HEX --confirm\n"
      "rfid save NAME.rfid PROTOCOL HEX | load NAME.rfid | files [AFTER.rfid]\n"
      "rfid prepare (check or create /sdcard/rfid on microSD)\n"
      "rfid browse [AFTER] | folder RELATIVE_PATH browse [AFTER]\n"
      "rfid [folder RELATIVE_PATH] raw_locate ENTRY (exact name, no analysis)\n"
      "rfid [folder RELATIVE_PATH] raw_list [AFTER] | raw_analyze FILE.raw (read-only)\n"
      "rfid raw_capture|raw_read ask|psk FILE.ask.raw [ms] | raw_emulate FILE.raw [ms]\n"
      "rfid [folder PATH] raw_rename OLD.raw NEW.raw --confirm | raw_delete FILE.raw --confirm\n"
      "rfid [folder RELATIVE_PATH] file_info FILE.rfid|FILE.raw (metadata only)\n"
      "rfid search TEXT [AFTER_FILE [AFTER_FOLDER]] (all RFID folders)\n"
      "rfid favorites [PAGE] | [folder PATH] pin|unpin|fav_up|fav_down FILE\n"
      "rfid mkdir RELATIVE_PATH | [folder RELATIVE_PATH] move FILE DEST_FOLDER --confirm\n"
      "Use / as the destination for the RFID library root.\n"
      "rfid locate ENTRY | folder RELATIVE_PATH locate ENTRY (exact name, no load)\n"
      "Prefix save/load/edit/rename/delete with folder RELATIVE_PATH for a subfolder.\n"
      "rfid info PROTOCOL HEX | layout PROTOCOL | signal ask|psk [REPORT.txt]\n"
      "rfid detect [ms] (passive) | tune HZ DUTY_PERMILLE [ms] (active field)\n"
      "rfid adjust HZ DUTY_PERMILLE (this console's running tune only)\n"
      "rfid job shows the first eligible sample and adjustment status after an adjustment.\n"
      "rfid timer HZ DUTY_PERMILLE | timer ticks DIVIDER_Q8 HIGH_TICKS (preview only)\n"
      "LEDC model shows calculated Hz and duty percent to four decimals.\n"
      "Use divider 571-1280 and 26-230 high ticks out of 256.\n"
      "Use 62500-140000 Hz, duty 100-900, duration 100-120000 ms in steps of 100.\n"
      "rfid config em4305 | em4305_read WORD PASSWORD | em4305_write WORD DATA PASSWORD --confirm\n"
      "rfid rename OLD.rfid NEW.rfid | edit NAME.rfid PROTOCOL HEX --confirm\n"
      "rfid delete NAME.rfid --confirm\n"
      "Use stop for an active job and off for the manual LF field.\n"
      "rfid status shows ON, PAUSED, OFF or UNCONFIRMED. OFF requires both outputs low.\n"
      "Retry rfid off if a manual stop is pending. Status alone does not retry it.\n"
      "Ctrl+C at an empty prompt stops LF radio, RAW, file_info, search, favorites, mkdir or "
      "move.\n"
      "For asynchronous operations, job shows completion, read activity and record details.\n"
      "Files: /sdcard/rfid.\n"
      "Quote protocol names containing spaces; HEX contains complete bytes, without spaces.");
}

int cmd_rfid_native_run(int argc, char **argv) {
  if (argc < 2)
    return -1;
  const char *action = argv[1];
  const char *folder = NULL;
  if (!strcmp(action, "folder")) {
    if (argc < 4 || !*argv[2] || strnlen(argv[2], RFID_FILE_NAME_SIZE) >= RFID_FILE_NAME_SIZE) {
      goto invalid;
    }
    folder = argv[2];
    argv += 2;
    argc -= 2;
    action = argv[1];
    if (strcmp(action, "browse") && strcmp(action, "locate") && strcmp(action, "save") &&
        strcmp(action, "raw_list") && strcmp(action, "raw_locate") &&
        strcmp(action, "raw_analyze") && strcmp(action, "file_info") &&
        strcmp(action, "raw_rename") && strcmp(action, "raw_delete") && strcmp(action, "load") &&
        strcmp(action, "edit") && strcmp(action, "delete") && strcmp(action, "rename") &&
        strcmp(action, "move") && strcmp(action, "pin") && strcmp(action, "unpin") &&
        strcmp(action, "fav_up") && strcmp(action, "fav_down")) {
      goto invalid;
    }
  }
  if (!strcmp(action, "timer")) {
    bool is_ticks = argc == 5 && !strcmp(argv[2], "ticks");
    if (!is_ticks && argc != 4)
      goto invalid;
    uint32_t first, second;
    rfid_timing_t preview;
    rfid_timing_text_t model;
    rfid_timing_units_t units = is_ticks ? RFID_TIMING_TICKS : RFID_TIMING_TARGET;
    if (!parse_number(argv[argc - 2], UINT32_MAX, &first) ||
        !parse_number(argv[argc - 1], UINT16_MAX, &second) ||
        rfid_timing_preview(units, first, (uint16_t)second, &preview) != ESP_OK ||
        rfid_timing_format(preview.divider_q8, preview.high_ticks, &model) != ESP_OK) {
      goto invalid;
    }
    printf("LEDC preview target_hz=%lu duty_permille=%u divider_q8=%u high_ticks=%u "
           "estimated_hz=%lu estimated_duty_permille=%u\n",
           (unsigned long)preview.target.frequency_hz,
           preview.target.duty_permille,
           preview.divider_q8,
           preview.high_ticks,
           (unsigned long)preview.timer.frequency_hz,
           preview.timer.duty_permille);
    printf("LEDC model frequency_hz=%s duty_percent=%s\n", model.hz, model.duty_percent);
    return 0;
  }
  if (!strcmp(action, "off")) {
    if (argc != 2)
      goto invalid;
    esp_err_t error = lf_rfid_field_stop_checked();
    if (cmd_rfid_native_report_idle_high(error == LF_RFID_ERR_OUTPUT_HIGH))
      return 1;
    if (error != ESP_OK) {
      printf("RFID field shutdown not confirmed: %s\n", esp_err_to_name(error));
      return 1;
    }
    puts("LF field OFF");
    return 0;
  }
  if (!strcmp(action, "catalog") && (argc == 2 || (argc == 3 && !strcmp(argv[2], "labels")))) {
    for (uint8_t id = 0; id < RFID_PROTOCOL_COUNT; id++) {
      const rfid_protocol_info_t *info = rfid_protocol_info(id);
      if (argc == 3) {
        char label[RFID_PROTOCOL_LABEL_SIZE];
        if (rfid_protocol_label(id, label, sizeof(label)) != ESP_OK)
          return 1;
        printf("%u: %s [%s]\n", id, label, info->name);
        continue;
      }
      printf("%u: %s (%u bytes, ASK=%u PSK=%u)\n",
             id,
             info->name,
             info->data_size,
             info->has_ask,
             info->has_psk);
    }
    return 0;
  }
  if (!strcmp(action, "name")) {
    rfid_protocol_id_t protocol;
    char name[RFID_FILE_NAME_SIZE];
    if ((argc != 3 && argc != 4) || rfid_protocol_find(argv[argc - 1], &protocol) != ESP_OK) {
      goto invalid;
    }
    rfid_name_style_t style = RFID_NAME_TOKEN;
    if (argc == 4) {
      if (!strcmp(argv[2], "date"))
        style = RFID_NAME_DATE;
      else if (!strcmp(argv[2], "date-first"))
        style = RFID_NAME_DATE_FIRST;
      else if (!strcmp(argv[2], "words"))
        style = RFID_NAME_WORDS;
      else if (!strcmp(argv[2], "words-first"))
        style = RFID_NAME_WORDS_FIRST;
      else
        goto invalid;
    }
    esp_err_t error = rfid_service_suggest_name_style(protocol, style, name, sizeof(name));
    if (error != ESP_OK) {
      puts(error == ESP_ERR_INVALID_STATE ? "Set the Highboy clock or use a different name style."
                                          : "RFID filename suggestion unavailable.");
      return 1;
    }
    puts(name);
    return 0;
  }
  if (!strcmp(action, "job") && argc == 2)
    return status();
  if (!strcmp(action, "stop") && argc == 2)
    return request_stop();
  rfid_service_request_t request = {.client = RFID_CLIENT_CONSOLE,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .timeout_ms = DEFAULT_TIMEOUT_MS};
  if (folder)
    strcpy(request.folder, folder);
  const char *filename = NULL;
  rfid_favorite_action_t favorite = RFID_FAVORITE_LIST;
  while (favorite < RFID_FAVORITE_COUNT && strcmp(action, s_favorite_commands[favorite]))
    favorite++;
  bool is_read_alias = !strcmp(action, "read") && argc >= 3 &&
                       (!strcmp(argv[2], "normal") || !strcmp(argv[2], "ask") ||
                        !strcmp(argv[2], "indala") || !strcmp(argv[2], "psk"));
  if (!strcmp(action, "scan") || is_read_alias) {
    if (argc > 4)
      goto invalid;
    request.operation = RFID_OPERATION_READ;
    if (argc >= 3 && strcmp(argv[2], "auto")) {
      if (!strcmp(argv[2], "ask") || !strcmp(argv[2], "normal"))
        request.protocol = RFID_PROTOCOL_ASK;
      else if (!strcmp(argv[2], "psk") || !strcmp(argv[2], "indala"))
        request.protocol = RFID_PROTOCOL_PSK;
      else if (rfid_protocol_find(argv[2], &request.protocol) != ESP_OK)
        goto invalid;
    }
    if (argc == 4 && (!parse_duration(argv[3], &request.timeout_ms) || !request.timeout_ms))
      goto invalid;
  } else if (!strcmp(action, "detect") || !strcmp(action, "tune") || !strcmp(action, "adjust")) {
    bool is_adjust = !strcmp(action, "adjust");
    bool has_drive = is_adjust || !strcmp(action, "tune");
    int required = has_drive ? 4 : 2;
    if (argc < required || argc > required + !is_adjust)
      goto invalid;
    if (has_drive) {
      uint32_t hz = 0;
      uint32_t duty = 0;
      if (!parse_number(argv[2], LF_RFID_MAX_HZ, &hz) || hz < LF_RFID_MIN_HZ ||
          !parse_number(argv[3], LF_RFID_MAX_DUTY_PERMILLE, &duty) ||
          duty < LF_RFID_MIN_DUTY_PERMILLE)
        goto invalid;
      request.drive = (rfid_service_drive_t){.frequency_hz = hz, .duty_permille = (uint16_t)duty};
    }
    if (is_adjust) {
      esp_err_t error = rfid_service_adjust(RFID_CLIENT_CONSOLE, s_ticket, &request.drive);
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Adjustment refused: %s", esp_err_to_name(error));
        led_signal_warning();
        printf("No available console tuning session (%s).\n", esp_err_to_name(error));
        return 1;
      }
      puts("Adjustment requested. Check the applied setting with rfid job.");
      return 0;
    }
    request.operation = has_drive ? RFID_OPERATION_TUNE : RFID_OPERATION_FIELD;
    request.timeout_ms = has_drive ? RFID_TUNE_DEFAULT_MS : RFID_FIELD_DEFAULT_MS;
    if (argc > required && (!parse_duration(argv[required], &request.timeout_ms) ||
                            !request.timeout_ms || request.timeout_ms % RFID_FIELD_SAMPLE_MS)) {
      goto invalid;
    }
  } else if (!strcmp(action, "signal")) {
    if (argc != 3 && argc != 4)
      goto invalid;
    request.operation = RFID_OPERATION_SIGNAL;
    if (!strcmp(argv[2], "ask"))
      request.protocol = RFID_PROTOCOL_ASK;
    else if (!strcmp(argv[2], "psk"))
      request.protocol = RFID_PROTOCOL_PSK;
    else
      goto invalid;
    request.timeout_ms = RFID_SIGNAL_DEFAULT_MS;
    if (argc == 4)
      filename = argv[3];
  } else if (!strcmp(action, "info")) {
    if (argc != 4 || !parse_record(argv[2], argv[3], &request.record))
      goto invalid;
    request.operation = RFID_OPERATION_INFO;
  } else if (!strcmp(action, "layout")) {
    if (argc != 3 || rfid_protocol_find(argv[2], &request.protocol) != ESP_OK)
      goto invalid;
    request.operation = RFID_OPERATION_LAYOUT;
    request.timeout_ms = 0;
  } else if (!strcmp(action, "config")) {
    if (argc != 3)
      goto invalid;
    request.operation = RFID_OPERATION_CONFIG;
    request.timeout_ms = 0;
    if (!strcmp(argv[2], "em4305"))
      request.target = RFID_PROGRAM_EM4305;
    else if (!strcmp(argv[2], "t5577"))
      request.target = RFID_PROGRAM_T5577;
    else
      goto invalid;
  } else if (!strcmp(action, "em4305_read") || !strcmp(action, "em4305_write")) {
    bool is_write = !strcmp(action, "em4305_write");
    uint32_t address = 0;
    if ((is_write && argc != 6) || (!is_write && argc != 4) ||
        (is_write && strcmp(argv[5], "--confirm")) ||
        !parse_number(argv[2], RFID_CONFIG_MEMORY_WORDS - 1U, &address) ||
        !parse_hex32(is_write ? argv[4] : argv[3], &request.password))
      goto invalid;
    request.operation = is_write ? RFID_OPERATION_EM4305_WRITE : RFID_OPERATION_EM4305_READ;
    request.target = RFID_PROGRAM_EM4305;
    request.timeout_ms = DEFAULT_TIMEOUT_MS;
    request.has_password = true;
    request.memory_address = (uint8_t)address;
    if (is_write) {
      if (!parse_hex32(argv[3], &request.memory_data))
        goto invalid;
    }
  } else if (!strcmp(action, "rename")) {
    if (argc != 4 || !argv[3][0] || strlen(argv[3]) >= sizeof(request.destination))
      goto invalid;
    request.operation = RFID_OPERATION_RENAME;
    filename = argv[2];
    strcpy(request.destination, argv[3]);
  } else if (!strcmp(action, "edit")) {
    if (argc != 6 || strcmp(argv[5], "--confirm") ||
        !parse_record(argv[3], argv[4], &request.record))
      goto invalid;
    request.operation = RFID_OPERATION_EDIT;
    filename = argv[2];
  } else if (!strcmp(action, "emulate")) {
    if (argc < 4 || argc > 5 || !parse_record(argv[2], argv[3], &request.record))
      goto invalid;
    request.operation = RFID_OPERATION_EMULATE;
    request.timeout_ms = 0;
    if (argc == 5 && !parse_duration(argv[4], &request.timeout_ms))
      goto invalid;
  } else if (!strcmp(action, "write")) {
    if (argc != 6 || strcmp(argv[5], "--confirm") ||
        !parse_record(argv[3], argv[4], &request.record))
      goto invalid;
    request.operation = RFID_OPERATION_WRITE;
    if (!strcmp(argv[2], "t5577"))
      request.target = RFID_PROGRAM_T5577;
    else if (!strcmp(argv[2], "em4305"))
      request.target = RFID_PROGRAM_EM4305;
    else
      goto invalid;
  } else if (!strcmp(action, "save")) {
    if (argc != 5 || !parse_record(argv[3], argv[4], &request.record))
      goto invalid;
    request.operation = RFID_OPERATION_SAVE;
    filename = argv[2];
  } else if (!strcmp(action, "load")) {
    if (argc != 3)
      goto invalid;
    request.operation = RFID_OPERATION_LOAD;
    filename = argv[2];
  } else if (favorite < RFID_FAVORITE_COUNT) {
    request.operation = RFID_OPERATION_FAVORITES;
    request.timeout_ms = 0;
    request.favorite.action = favorite;
    if (favorite == RFID_FAVORITE_LIST) {
      uint32_t page = 1;
      if (argc > 3 || (argc == 3 && !parse_number(argv[2], RFID_FILE_FAVORITE_PAGES, &page)) ||
          !page)
        goto invalid;
      request.favorite.page = page - 1U;
    } else {
      if (argc != 3 ||
          !rfid_text_favorite_query_is_valid(&request.favorite, request.folder, argv[2]))
        goto invalid;
      filename = argv[2];
    }
  } else if (!strcmp(action, "mkdir")) {
    if (argc != 3 || !argv[2][0] || !rfid_text_folder_is_writable(argv[2]))
      goto invalid;
    request.operation = RFID_OPERATION_CREATE_FOLDER;
    request.timeout_ms = 0;
    strcpy(request.folder, argv[2]);
  } else if (!strcmp(action, "move")) {
    if (argc != 5 || strcmp(argv[4], "--confirm") || !argv[3][0])
      goto invalid;
    const char *destination = !strcmp(argv[3], "/") ? "" : argv[3];
    if (!rfid_text_move_is_valid(request.folder, argv[2], destination))
      goto invalid;
    request.operation = RFID_OPERATION_MOVE;
    request.timeout_ms = 0;
    filename = argv[2];
    strcpy(request.destination, destination);
  } else if (!strcmp(action, "search")) {
    if (argc < 3 || argc > 5)
      goto invalid;
    const char *after = argc > 3 ? argv[3] : "";
    const char *parent = argc > 4 ? argv[4] : "";
    if ((argc > 3 && !*after) || (argc > 4 && !*parent) ||
        !rfid_text_search_is_valid(argv[2], parent, after))
      goto invalid;
    request.operation = RFID_OPERATION_SEARCH;
    request.timeout_ms = 0;
    strcpy(request.query, argv[2]);
    strcpy(request.name, after);
    strcpy(request.folder, parent);
  } else if (!strcmp(action, "file_info")) {
    if (argc != 3 ||
        (!rfid_text_raw_name_is_valid(argv[2]) && !rfid_text_name_is_valid(argv[2], false)))
      goto invalid;
    request.operation = RFID_OPERATION_FILE_INFO;
    request.timeout_ms = 0;
    filename = argv[2];
  } else if (!strcmp(action, "raw_rename")) {
    if (argc != 5 || strcmp(argv[4], "--confirm") ||
        !rfid_text_raw_rename_is_valid(request.folder, argv[2], argv[3]))
      goto invalid;
    request.operation = RFID_OPERATION_RAW_RENAME;
    request.timeout_ms = 0;
    filename = argv[2];
    strcpy(request.destination, argv[3]);
  } else if (!strcmp(action, "raw_delete")) {
    if (argc != 4 || strcmp(argv[3], "--confirm") ||
        !rfid_text_folder_is_writable(request.folder) || !rfid_text_raw_name_is_valid(argv[2]))
      goto invalid;
    request.operation = RFID_OPERATION_RAW_DELETE;
    request.timeout_ms = 0;
    filename = argv[2];
  } else if (!strcmp(action, "raw_analyze")) {
    if (argc != 3 || !rfid_text_raw_name_is_valid(argv[2]))
      goto invalid;
    request.operation = RFID_OPERATION_RAW_ANALYZE;
    request.timeout_ms = 0;
    filename = argv[2];
  } else if (!strcmp(action, "raw_read") || !strcmp(action, "raw_capture")) {
    if (argc < 4 || argc > 5 ||
        (!strcmp(argv[2], "ask") && rfid_text_raw_part(argv[3]) != RFID_RAW_PART_ASK) ||
        (!strcmp(argv[2], "psk") && rfid_text_raw_part(argv[3]) != RFID_RAW_PART_PSK) ||
        (strcmp(argv[2], "ask") && strcmp(argv[2], "psk")) || !rfid_text_raw_name_is_valid(argv[3]))
      goto invalid;
    request.operation = RFID_OPERATION_RAW_CAPTURE;
    request.protocol = !strcmp(argv[2], "psk") ? RFID_PROTOCOL_PSK : RFID_PROTOCOL_ASK;
    request.is_archive = true;
    request.timeout_ms = DEFAULT_TIMEOUT_MS;
    if (argc == 5 && (!parse_duration(argv[4], &request.timeout_ms) || !request.timeout_ms))
      goto invalid;
    filename = argv[3];
  } else if (!strcmp(action, "raw_emulate")) {
    if (argc < 3 || argc > 4 || !rfid_text_raw_name_is_valid(argv[2]))
      goto invalid;
    request.operation = RFID_OPERATION_RAW_EMULATE;
    request.is_archive = true;
    request.timeout_ms = DEFAULT_TIMEOUT_MS;
    if (argc == 4 && (!parse_duration(argv[3], &request.timeout_ms) || !request.timeout_ms))
      goto invalid;
    filename = argv[2];
  } else if (!strcmp(action, "raw_list")) {
    if (argc > 3)
      goto invalid;
    request.operation = RFID_OPERATION_RAW_LIST;
    request.timeout_ms = 0;
    request.include_folders = true;
    if (argc == 3)
      filename = argv[2];
  } else if (!strcmp(action, "prepare")) {
    if (argc != 2)
      goto invalid;
    request.operation = RFID_OPERATION_PREPARE;
    request.timeout_ms = 0;
  } else if (!strcmp(action, "locate") || !strcmp(action, "raw_locate")) {
    if (argc != 3)
      goto invalid;
    request.operation =
        !strcmp(action, "locate") ? RFID_OPERATION_LOCATE : RFID_OPERATION_RAW_LOCATE;
    request.timeout_ms = 0;
    request.include_folders = true;
    filename = argv[2];
  } else if (!strcmp(action, "files") || !strcmp(action, "browse")) {
    if (argc > 3)
      goto invalid;
    request.operation = RFID_OPERATION_LIST;
    request.include_folders = !strcmp(action, "browse");
    if (argc == 3)
      filename = argv[2];
  } else if (!strcmp(action, "delete")) {
    if (argc != 4 || strcmp(argv[3], "--confirm"))
      goto invalid;
    request.operation = RFID_OPERATION_DELETE;
    filename = argv[2];
  } else if (!strcmp(action, "catalog") || !strcmp(action, "job") || !strcmp(action, "stop")) {
    goto invalid;
  } else {
    return -1;
  }
  if (request.record.length)
    request.protocol = request.record.protocol;
  if (filename) {
    if (!*filename || strnlen(filename, sizeof(request.name)) >= sizeof(request.name))
      goto invalid;
    strcpy(request.name, filename);
  }
  uint32_t ticket = 0;
  esp_err_t error = rfid_service_start(&request, &ticket);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Request refused: %s", esp_err_to_name(error));
    led_signal_warning();
    if (error == ESP_ERR_INVALID_STATE) {
      puts("RFID busy. Wait for the active operation to finish.");
    } else if (error == ESP_ERR_NO_MEM) {
      puts("Not enough memory to start RFID.");
    } else if (error == ESP_ERR_NOT_SUPPORTED && request.operation == RFID_OPERATION_CONFIG) {
      puts("T5577 config read unsupported. Use rfid layout for a calculated plan.");
    } else if (error == ESP_ERR_NOT_SUPPORTED && (filename || folder)) {
      puts("RFID filename unsupported on microSD, try an ASCII filename.");
    } else {
      printf("RFID: %s\n", esp_err_to_name(error));
    }
    return 1;
  }
  s_ticket = ticket;
  s_operation = request.operation;
  s_favorite = request.favorite;
  if (rfid_service_is_organization(request.operation) ||
      request.operation == RFID_OPERATION_SEARCH || request.operation == RFID_OPERATION_LOAD ||
      request.operation == RFID_OPERATION_EDIT || request.operation == RFID_OPERATION_FAVORITES ||
      request.operation == RFID_OPERATION_SIGNAL ||
      rfid_service_is_file_report(request.operation) ||
      rfid_service_is_listing(request.operation)) {
    memcpy(s_job_folder, request.folder, sizeof(s_job_folder));
    memcpy(s_job_name, request.name, sizeof(s_job_name));
  } else {
    memset(s_job_folder, 0, sizeof(s_job_folder));
    memset(s_job_name, 0, sizeof(s_job_name));
  }
  memset(s_job_argument, 0, sizeof(s_job_argument));
  if (request.operation == RFID_OPERATION_SEARCH)
    strcpy(s_job_argument, request.query);
  if (request.operation == RFID_OPERATION_MOVE || request.operation == RFID_OPERATION_RAW_RENAME)
    strcpy(s_job_argument, request.destination);
  s_reader = request.protocol;
  s_reader_timeout_ms = request.timeout_ms;
  s_is_browsing = request.include_folders;
  s_unchanged_name =
      request.operation == RFID_OPERATION_RENAME && !strcmp(request.name, request.destination);
  printf("RFID ticket %lu accepted; use rfid job.\n", (unsigned long)ticket);
  return 0;
invalid:
  cmd_rfid_native_help();
  return 1;
}

static int request_stop(void) {
  esp_err_t error = rfid_service_stop(s_ticket);
  if (error != ESP_OK) {
    printf("RFID stop: %s\n", esp_err_to_name(error));
    return 1;
  }
  puts("Stop requested. Use rfid job to confirm release.");
  return 0;
}

static bool parse_number(const char *text, uint32_t maximum, uint32_t *out_value) {
  if (text == NULL || !*text || strspn(text, "0123456789") != strlen(text))
    return false;
  errno = 0;
  char *end;
  unsigned long value = strtoul(text, &end, DECIMAL_BASE);
  if (errno || *end || value > maximum)
    return false;
  *out_value = (uint32_t)value;
  return true;
}
static bool parse_duration(const char *text, uint32_t *out_ms) {
  return parse_number(text, RFID_SERVICE_MAX_MS, out_ms);
}
static bool parse_hex32(const char *text, uint32_t *out_value) {
  if (!text || !*text || strlen(text) > sizeof(uint32_t) * 2U ||
      strspn(text, "0123456789abcdefABCDEF") != strlen(text))
    return false;
  errno = 0;
  char *end = NULL;
  unsigned long value = strtoul(text, &end, HEX_BASE);
  if (errno || !end || *end || value > UINT32_MAX)
    return false;
  *out_value = (uint32_t)value;
  return true;
}
static bool
parse_record(const char *protocol, const char *hex, rfid_protocol_record_t *out_record) {
  memset(out_record, 0, sizeof(*out_record));
  if (rfid_protocol_find(protocol, &out_record->protocol) != ESP_OK)
    return false;
  out_record->length = rfid_protocol_info(out_record->protocol)->data_size;
  if (strlen(hex) != out_record->length * HEX_PER_BYTE)
    return false;
  const char *digits = "0123456789ABCDEF";
  for (uint8_t i = 0; i < out_record->length; i++) {
    uint8_t value = 0;
    for (uint8_t nibble = 0; nibble < HEX_PER_BYTE; nibble++) {
      char ch = hex[i * HEX_PER_BYTE + nibble];
      if (ch >= 'a' && ch <= 'f')
        ch -= 'a' - 'A';
      const char *found = strchr(digits, ch);
      if (found == NULL)
        return false;
      value = (value << NIBBLE_SHIFT) | (found - digits);
    }
    out_record->data[i] = value;
  }
  return true;
}
static int status(void) {
  rfid_service_snapshot_t snapshot;
  esp_err_t error = rfid_service_status(s_ticket, &snapshot);
  const rfid_service_selection_t selection = {
      .reader = s_reader,
      .folder = s_is_browsing || s_operation == RFID_OPERATION_SEARCH ||
                        s_operation == RFID_OPERATION_FAVORITES
                    ? s_job_folder
                    : NULL,
      .after = s_job_name,
      .query = s_job_argument,
      .favorite = s_favorite};
  if (error == ESP_OK &&
      !rfid_service_status_matches(s_ticket, s_operation, &selection, &snapshot)) {
    error = ESP_ERR_INVALID_RESPONSE;
  }
  if (error == ESP_ERR_INVALID_RESPONSE ||
      (error == ESP_OK && snapshot.stage == RFID_STAGE_FAILED &&
       snapshot.error == ESP_ERR_INVALID_RESPONSE)) {
    if (rfid_service_is_listing(s_operation))
      puts("Invalid RFID file list.");
    if (rfid_service_has_report(s_operation) && s_operation != RFID_OPERATION_CONFIG &&
        s_operation != RFID_OPERATION_RAW_ANALYZE) {
      puts("No valid RFID report.");
    }
  }
  if (error != ESP_OK) {
    printf("RFID: %s\n", esp_err_to_name(error));
    if (s_operation == RFID_OPERATION_SIGNAL && *s_job_name) {
      printf("Report unconfirmed. Check " RFID_FILE_DIRECTORY "/%s before retrying.\n", s_job_name);
    } else if (rfid_service_is_raw_change(s_operation)) {
      puts("RAW change unconfirmed. Check raw_list and favorites before retrying.");
    } else if (rfid_service_is_organization(s_operation)) {
      puts("Folder change unconfirmed. Browse the library before retrying.");
    } else if (s_operation == RFID_OPERATION_RENAME || s_operation == RFID_OPERATION_DELETE) {
      puts("File change unconfirmed. Check browse and favorites before retrying.");
    }
    if (s_operation == RFID_OPERATION_FAVORITES && s_favorite.action != RFID_FAVORITE_LIST) {
      puts("Change unconfirmed. Check rfid favorites before retrying.");
    }
    if (s_operation == RFID_OPERATION_WRITE)
      puts("Write outcome unknown. Tag unverified.");
    return 1;
  }
  printf("ticket=%lu operation=%u stage=%u active=%u error=%s cleanup=%s pulses=%lu "
         "write_submitted=%u\n",
         (unsigned long)snapshot.ticket,
         snapshot.operation,
         snapshot.stage,
         snapshot.active,
         esp_err_to_name(snapshot.error),
         esp_err_to_name(snapshot.cleanup_error),
         (unsigned long)snapshot.pulses,
         snapshot.write_submitted);
  if (snapshot.active && snapshot.stage == RFID_STAGE_STOPPING) {
    puts("RFID stopping. Resources still held.");
  } else if (!snapshot.active && snapshot.stage == RFID_STAGE_CANCELLED) {
    puts("RFID cancelled. Resources released.");
  } else if (snapshot.operation == RFID_OPERATION_EMULATE) {
    if (snapshot.active && snapshot.stage == RFID_STAGE_EMULATING) {
      puts("Emulation active. Use rfid stop or Ctrl+C on an empty line.");
    } else if (!snapshot.active && snapshot.stage == RFID_STAGE_DONE) {
      puts("Emulation finished. Resources released.");
    }
  }
  if (snapshot.operation == RFID_OPERATION_READ) {
    const rfid_protocol_info_t *info = rfid_protocol_info(s_reader);
    const char *reader = info                            ? info->name
                         : s_reader == RFID_PROTOCOL_ASK ? "ask"
                         : s_reader == RFID_PROTOCOL_PSK ? "psk"
                                                         : "auto";
    printf("reader=\"%s\" timeout_ms=%lu\n", reader, (unsigned long)s_reader_timeout_ms);
  }
  if (snapshot.operation == RFID_OPERATION_READ && snapshot.stage == RFID_STAGE_READING) {
    uint8_t flags = snapshot.read_flags;
    if (!flags) {
      puts("Reader settling");
    } else {
      printf("mode=%s auto=%u signal=%u confirming=%u\n",
             flags & RFID_READ_PSK ? "PSK" : "ASK",
             !!(flags & RFID_READ_AUTO),
             !!(flags & RFID_READ_SIGNAL),
             !!(flags & RFID_READ_CANDIDATE));
    }
  }
  if (snapshot.operation == RFID_OPERATION_READ && snapshot.read_activity.last_mode) {
    const rfid_service_read_activity_t *activity = &snapshot.read_activity;
    printf("last_mode=%s ask_starts=%u psk_starts=%u signal_starts=%lu candidate_starts=%u\n",
           activity->last_mode == RFID_READ_PSK ? "PSK" : "ASK",
           activity->ask_starts,
           activity->psk_starts,
           (unsigned long)activity->signal_starts,
           activity->candidate_starts);
    uint8_t size = rfid_service_history_size(activity);
    if (size) {
      printf("Read events %lu-%lu",
             (unsigned long)(activity->event_count - size + 1),
             (unsigned long)activity->event_count);
      for (uint8_t i = 0; i < size; i++) {
        printf("%s%s", i ? " > " : "  ", rfid_service_event_label(activity->events[i]));
      }
      putchar('\n');
    }
  }
  if ((rfid_service_is_measurement(snapshot.operation) ||
       snapshot.operation == RFID_OPERATION_SIGNAL ||
       snapshot.operation == RFID_OPERATION_CONFIG) &&
      snapshot.stage == RFID_STAGE_FAILED && snapshot.error == LF_RFID_ERR_OUTPUT_HIGH) {
    puts("LF output high. Check GPIO2 and GPIO11 before retrying.");
  }
  if (snapshot.adjustment_window) {
    const char *state = "sampled";
    if (rfid_service_adjustment_pending(&snapshot)) {
      state = snapshot.stage == RFID_STAGE_READING ? "pending" : "not_sampled";
    }
    printf("adjustment_first_sample=%u adjustment=%s\n", snapshot.adjustment_window, state);
  }
  if (rfid_service_is_measurement(snapshot.operation) && snapshot.active) {
    const rfid_service_field_t *sample = &snapshot.field;
    if (sample->windows) {
      printf("samples=%u field=%u measured_hz=%lu data_edges=%lu",
             sample->windows,
             sample->has_carrier,
             (unsigned long)sample->measured_hz,
             (unsigned long)sample->data_edges);
      if (snapshot.operation == RFID_OPERATION_TUNE) {
        printf(" target_hz=%lu duty_permille=%u",
               (unsigned long)sample->drive.frequency_hz,
               sample->drive.duty_permille);
        printf(" timer_hz=%lu timer_duty_permille=%u",
               (unsigned long)sample->timer.frequency_hz,
               sample->timer.duty_permille);
      }
      putchar('\n');
    } else {
      puts("Waiting for the first field sample.");
    }
  }
  if (s_unchanged_name && snapshot.operation == RFID_OPERATION_RENAME &&
      snapshot.stage == RFID_STAGE_DONE) {
    puts("Filename unchanged. Existing file verified.");
  }
  if (s_operation == RFID_OPERATION_WRITE && snapshot.stage == RFID_STAGE_FAILED) {
    if (snapshot.error == ESP_ERR_TIMEOUT) {
      puts("Write timed out.");
    } else if (!snapshot.write_submitted && snapshot.error == ESP_ERR_NOT_SUPPORTED) {
      puts("Write unsupported for this target.");
    } else if (snapshot.has_record && snapshot.error == ESP_ERR_INVALID_RESPONSE) {
      puts("Readback mismatch.");
    }
  }
  if (snapshot.write_submitted && snapshot.stage >= RFID_STAGE_STOPPING) {
    if (snapshot.stage == RFID_STAGE_STOPPING) {
      puts("Write result pending release.");
    } else if (snapshot.stage == RFID_STAGE_DONE) {
      puts("Readback verified.");
    } else {
      puts("Tag unverified. Its contents may have changed.");
      return 1;
    }
  }
  if (snapshot.has_record && snapshot.stage == RFID_STAGE_DONE) {
    if (snapshot.operation == RFID_OPERATION_READ || snapshot.operation == RFID_OPERATION_LOAD) {
      char brief[RFID_PROTOCOL_BRIEF_SIZE];
      if (rfid_protocol_display_summary(&snapshot.record, brief, sizeof(brief)) != ESP_OK) {
        puts("RFID description unavailable.");
        return 1;
      }
      if (rfid_protocol_describe_record(
              &snapshot.record, snapshot.report, sizeof(snapshot.report)) != ESP_OK) {
        puts("RFID record details unavailable.");
        return 1;
      }
      if (snapshot.operation == RFID_OPERATION_LOAD && s_job_name[0]) {
        printf("File  " RFID_FILE_DIRECTORY "/%s%s%s\n",
               s_job_folder,
               s_job_folder[0] ? "/" : "",
               s_job_name);
      }
      printf("Format summary: %s\n", brief);
      puts(snapshot.report);
    }
    printf("%s: ", rfid_protocol_info(snapshot.record.protocol)->name);
    for (uint8_t i = 0; i < snapshot.record.length; i++)
      printf("%02X", snapshot.record.data[i]);
    putchar('\n');
  }
  if ((snapshot.operation == RFID_OPERATION_RENAME || snapshot.operation == RFID_OPERATION_DELETE ||
       snapshot.operation == RFID_OPERATION_MOVE) &&
      snapshot.stage == RFID_STAGE_FAILED && snapshot.error == ESP_ERR_INVALID_RESPONSE) {
    puts("Check the favorites index.");
  } else if ((snapshot.operation == RFID_OPERATION_SAVE ||
              snapshot.operation == RFID_OPERATION_RENAME) &&
             snapshot.stage == RFID_STAGE_FAILED) {
    if (snapshot.error == RFID_FILE_ERR_NAME_IN_USE) {
      puts("RFID name already in use. Choose another filename.");
    } else if (snapshot.error == ESP_ERR_INVALID_STATE || snapshot.error == ESP_FAIL) {
      puts("Check the microSD card and RFID directory.");
    }
  } else if ((snapshot.operation == RFID_OPERATION_LOAD ||
              snapshot.operation == RFID_OPERATION_EDIT) &&
             snapshot.stage == RFID_STAGE_FAILED) {
    if (snapshot.error == ESP_ERR_NOT_SUPPORTED) {
      puts("Unsupported RFID file version or protocol.");
    } else if (snapshot.error == ESP_ERR_INVALID_RESPONSE) {
      puts("Invalid RFID file. Check its header and data.");
    } else if (snapshot.error == ESP_ERR_INVALID_SIZE) {
      printf("Invalid RFID file size. Expected 1 to %u bytes.\n", RFID_FILE_TEXT_MAX);
    } else if (snapshot.error == ESP_ERR_NOT_FOUND) {
      puts("RFID file not found. Check the folder and filename.");
    }
  } else if (snapshot.operation == RFID_OPERATION_PREPARE) {
    if (snapshot.stage == RFID_STAGE_DONE)
      puts("Library ready at " RFID_FILE_DIRECTORY ".");
    if (snapshot.stage == RFID_STAGE_STARTING)
      puts("Checking " RFID_FILE_DIRECTORY ".");
    if (snapshot.stage == RFID_STAGE_FAILED)
      puts("Check " RFID_FILE_DIRECTORY " and the microSD card.");
  } else if (rfid_service_is_raw_change(snapshot.operation)) {
    bool is_rename = snapshot.operation == RFID_OPERATION_RAW_RENAME;
    printf("RAW %s  %s%s%s\n",
           is_rename ? "rename" : "delete",
           s_job_folder,
           *s_job_folder ? "/" : "",
           s_job_name);
    if (is_rename)
      printf("New filename  %s\n", s_job_argument);
    if (snapshot.stage == RFID_STAGE_DONE)
      puts(is_rename ? "RAW file renamed." : "RAW file deleted.");
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == RFID_FILE_ERR_NAME_IN_USE)
        puts("Destination already exists.");
      else if (snapshot.error == ESP_ERR_NOT_FOUND)
        puts("RAW source file not found.");
      else if (snapshot.error == ESP_ERR_INVALID_RESPONSE)
        puts("Check the favorites index.");
      else
        puts("Check the RAW file and microSD card before retrying.");
    }
  } else if (rfid_service_is_organization(snapshot.operation)) {
    bool is_move = snapshot.operation == RFID_OPERATION_MOVE;
    if (is_move) {
      printf("Move  %s%s%s -> %s%s%s\n",
             s_job_folder,
             *s_job_folder ? "/" : "",
             s_job_name,
             s_job_argument,
             *s_job_argument ? "/" : "",
             s_job_name);
    } else {
      printf("New folder  %s\n", s_job_folder);
    }
    if (snapshot.stage == RFID_STAGE_DONE)
      puts(is_move ? "File moved." : "Folder created.");
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == RFID_FILE_ERR_NAME_IN_USE)
        puts("Destination already exists.");
      else if (snapshot.error == ESP_ERR_NOT_FOUND)
        puts("Missing source or parent folder.");
      else
        puts("Check the library and microSD card before retrying.");
    }
  } else if (snapshot.operation == RFID_OPERATION_FAVORITES) {
    if (s_favorite.action != RFID_FAVORITE_LIST) {
      printf("Favorite  %s  %s%s%s\n",
             s_favorite_commands[s_favorite.action],
             s_job_folder,
             *s_job_folder ? "/" : "",
             s_job_name);
    }
    if (snapshot.stage == RFID_STAGE_STARTING)
      puts("Checking favorites.");
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == ESP_ERR_NOT_FOUND)
        puts("File, favorite or page not found.");
      else if (snapshot.error == ESP_ERR_INVALID_SIZE)
        printf("Favorites full (%u) or file beyond the folder scan limit (%u).\n",
               RFID_FILE_FAVORITE_MAX,
               RFID_FILE_SCAN_MAX);
      else if (snapshot.error == ESP_ERR_NOT_ALLOWED)
        puts("Favorite already at the edge.");
      else if (snapshot.error == ESP_ERR_NO_MEM)
        puts("Not enough memory for favorites.");
      else
        puts("Check the favorites index and microSD card.");
    }
    if (snapshot.stage == RFID_STAGE_DONE) {
      const rfid_file_favorites_t *favorites = &snapshot.favorites;
      unsigned page = favorites->position / RFID_FILE_PATH_PAGE_SIZE;
      printf("Favorites  %u  Page %u\n", favorites->total, page + 1U);
      if (!favorites->total)
        puts("No favorites.");
      for (uint8_t i = 0; i < favorites->paths.count; i++) {
        const rfid_file_path_t *entry = &favorites->paths.entries[i];
        unsigned index = page * RFID_FILE_PATH_PAGE_SIZE + i;
        printf("%c %u %s%s%s\n",
               index == favorites->position ? '>' : ' ',
               index + 1U,
               entry->folder,
               *entry->folder ? "/" : "",
               entry->name);
      }
      if (favorites->paths.has_more)
        printf("Next: rfid favorites %u\n", page + 2U);
    }
  } else if (snapshot.operation == RFID_OPERATION_SEARCH) {
    printf("Search  %s\n", s_job_argument);
    if (snapshot.stage == RFID_STAGE_STARTING)
      puts("Searching RFID folders.");
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == ESP_ERR_INVALID_SIZE)
        puts("Too many entries to search.");
      else if (snapshot.error == ESP_ERR_NO_MEM)
        puts("Not enough memory to search.");
      else
        puts("Search failed. Check the microSD card.");
    }
    if (snapshot.stage == RFID_STAGE_DONE) {
      if (!snapshot.paths.count)
        puts("No matching files.");
      for (uint8_t i = 0; i < snapshot.paths.count; i++) {
        const rfid_file_path_t *entry = &snapshot.paths.entries[i];
        printf("%s%s%s\n", entry->folder, *entry->folder ? "/" : "", entry->name);
      }
      if (snapshot.paths.has_more) {
        const rfid_file_path_t *last = &snapshot.paths.entries[snapshot.paths.count - 1U];
        printf("Next: rfid search \"%s\" \"%s\"", s_job_argument, last->name);
        if (*last->folder)
          printf(" \"%s\"", last->folder);
        puts("");
      }
    }
  } else if (rfid_service_is_location(snapshot.operation) &&
             snapshot.stage == RFID_STAGE_STARTING) {
    puts("Finding entry.");
  } else if (rfid_service_is_listing(snapshot.operation) && snapshot.stage == RFID_STAGE_FAILED) {
    if (snapshot.error == ESP_ERR_NO_MEM) {
      puts("Not enough memory to list files.");
    } else if (snapshot.error == ESP_ERR_NOT_FOUND) {
      puts(rfid_service_is_location(snapshot.operation)
               ? "RFID entry not found. Check the folder and exact name."
               : "RFID folder not found. Check the parent folder.");
    } else if (snapshot.error == ESP_ERR_INVALID_SIZE) {
      printf("Over %u entries in " RFID_FILE_DIRECTORY ".\n", RFID_FILE_SCAN_MAX);
    } else if (snapshot.error == ESP_ERR_INVALID_STATE || snapshot.error == ESP_FAIL) {
      puts("Check " RFID_FILE_DIRECTORY " and the microSD card.");
    }
  } else if (rfid_service_is_listing(snapshot.operation) && snapshot.stage == RFID_STAGE_DONE) {
    bool located = rfid_service_is_location(snapshot.operation);
    unsigned index = snapshot.files.position % RFID_FILE_PAGE_SIZE;
    if (located) {
      printf("Located entry on page %u, row %u\n",
             snapshot.files.position / RFID_FILE_PAGE_SIZE + 1U,
             index + 1U);
      if (snapshot.files.cursor[0])
        printf("Previous page ends at %s\n", snapshot.files.cursor);
    }
    for (uint8_t i = 0; i < snapshot.files.count; i++) {
      if (located && i == index)
        fputs("> ", stdout);
      if (snapshot.files.is_folder[i])
        fputs("[folder] ", stdout);
      puts(snapshot.files.names[i]);
    }
    if (snapshot.files.has_more && rfid_service_is_raw(snapshot.operation)) {
      puts("More entries: repeat raw_list with the last name as cursor");
    } else if (snapshot.files.has_more) {
      puts(s_is_browsing ? "More entries: repeat browse with the last name as cursor"
                         : "More files: use rfid files LAST_NAME.rfid");
    }
  } else if (snapshot.operation == RFID_OPERATION_FILE_INFO) {
    printf("File  %s%s%s\n", s_job_folder, *s_job_folder ? "/" : "", s_job_name);
    if (snapshot.stage == RFID_STAGE_STARTING)
      puts("Checking file information.");
    if (snapshot.stage == RFID_STAGE_DONE)
      puts(snapshot.report);
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == ESP_ERR_NOT_FOUND)
        puts("File not found. Check the folder and filename.");
      else if (snapshot.error == ESP_ERR_NO_MEM)
        puts("Not enough memory to inspect file.");
      else
        puts("Cannot inspect file. Check the filename and microSD card.");
    }
  } else if (snapshot.operation == RFID_OPERATION_RAW_ANALYZE) {
    printf("RAW file  %s%s%s\n", s_job_folder, *s_job_folder ? "/" : "", s_job_name);
    if (snapshot.stage == RFID_STAGE_DONE)
      puts(snapshot.report);
    if (snapshot.stage == RFID_STAGE_FAILED) {
      if (snapshot.error == ESP_ERR_NOT_SUPPORTED)
        puts("Unsupported RAW version.");
      else if (snapshot.error == ESP_ERR_NOT_FOUND)
        puts("RAW file not found. Check the folder and filename.");
      else if (snapshot.error == ESP_ERR_INVALID_RESPONSE)
        puts("Malformed RAW file.");
      else if (snapshot.error == ESP_ERR_INVALID_SIZE)
        puts("RAW file empty or over 4 MiB.");
      else if (snapshot.error == ESP_ERR_NO_MEM)
        puts("Not enough memory to analyze RAW file.");
      else
        puts("Check the RAW filename, folder and microSD card.");
    }
  } else if (snapshot.operation == RFID_OPERATION_SIGNAL) {
    if (snapshot.stage == RFID_STAGE_DONE) {
      if (*s_job_name)
        printf("Report saved  " RFID_FILE_DIRECTORY "/%s\n", s_job_name);
      puts(snapshot.report);
    } else if (snapshot.stage == RFID_STAGE_FAILED && *s_job_name) {
      if (snapshot.error == RFID_FILE_ERR_REPORT_IN_USE) {
        printf("Report name already in use  " RFID_FILE_DIRECTORY "/%s\n", s_job_name);
      } else if (snapshot.error == ESP_ERR_INVALID_STATE || snapshot.error == ESP_FAIL) {
        puts("Check the LF frontend and the microSD report destination.");
      }
    }
  } else if (snapshot.operation == RFID_OPERATION_CONFIG && snapshot.stage == RFID_STAGE_FAILED) {
    puts("No verified public EM4305 configuration. Protection state unknown.");
  } else if (snapshot.stage == RFID_STAGE_DONE && rfid_service_has_report(snapshot.operation)) {
    puts(snapshot.report);
  }
  if (rfid_service_can_inspect_file(&snapshot)) {
    if (*s_job_folder)
      printf("Inspect with rfid folder \"%s\" file_info \"%s\"\n", s_job_folder, s_job_name);
    else
      printf("Inspect with rfid file_info \"%s\"\n", s_job_name);
  }
  return snapshot.error != ESP_OK || snapshot.cleanup_error != ESP_OK;
}
