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

#include "rfid_menu_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"

#include "button_ui.h"
#include "control_skin_ui.h"
#include "keyboard_ui.h"
#include "led_control.h"
#include "lf_rfid.h"
#include "menu_component_ui.h"
#include "msgbox_ui.h"
#include "notify_ui.h"
#include "rfid_config.h"
#include "rfid_font_data.h"
#include "rfid_service.h"
#include "rfid_text.h"
#include "rfid_timing.h"
#include "ui_chrome.h"
#include "ui_list.h"
#include "ui_manager.h"
#include "ui_metrics.h"
#include "ui_theme.h"

#define REFRESH_MS              100U
#define SUCCESS_RETURN_MS       1500U
#define READ_TIMEOUT_MS         30000U
#define WRITE_TIMEOUT_MS        30000U
#define HEX_PER_BYTE            2U
#define DECIMAL_BASE            10U
#define UTF8_CONTINUATION_MIN   0x80U
#define HEX_RADIX               16U
#define HEX_NIBBLE_BITS         4U
#define HEX_SIZE                (RFID_PROTOCOL_DATA_MAX * HEX_PER_BYTE + 1U)
#define CURSOR_INITIAL_CAPACITY 16U
#define CURSOR_LIMIT         ((RFID_FILE_SCAN_MAX + RFID_FILE_PAGE_SIZE - 1U) / RFID_FILE_PAGE_SIZE)
#define SEARCH_PAGE_LIMIT    (RFID_FILE_SCAN_MAX / RFID_FILE_PATH_PAGE_SIZE)
#define ARCHIVE_ALL_QUERY    "."
#define CURSOR_GROWTH        2U
#define FOLDER_DEPTH_LIMIT   (RFID_FILE_NAME_SIZE / 2U)
#define FILE_EXTENSION       ".rfid"
#define FILE_DISPLAY_SIZE    (RFID_FILE_NAME_SIZE * 2U)
#define DELETE_PREVIEW_BYTES 7U
#define DELETE_PREVIEW_SIZE  (DELETE_PREVIEW_BYTES * (HEX_PER_BYTE + 1U) + sizeof(" ..."))
#define FILE_PROMPT_SIZE                                                \
  (FILE_DISPLAY_SIZE + RFID_PROTOCOL_LABEL_SIZE + DELETE_PREVIEW_SIZE + \
   sizeof("Replace saved data?\n\n"))
#define REPORT_EXTENSION    ".txt"
#define HOME_SAVED_INDEX    1
#define RECORD_INFO_INDEX   5
#define RECORD_LAYOUT_INDEX 6
#define MANUAL_LAYOUT_INDEX 3
#define PROTOCOL_PAGE_COUNT 2
#define PROTOCOLS_PER_PAGE  ((RFID_PROTOCOL_COUNT + PROTOCOL_PAGE_COUNT - 1) / PROTOCOL_PAGE_COUNT)
_Static_assert(PROTOCOLS_PER_PAGE + 2 <= MENU_COMP_MAX_ITEMS,
               "Allow Automatic and page navigation");
#define RECORD_EDIT_INDEX          7
#define RECORD_FILE_OR_RETRY_INDEX 8
#define RECORD_DELETE_INDEX        9
#define ICON_RFID                  "/assets/icons/contactless.bin"
#define ICON_READ                  "/assets/icons/sensors.bin"
#define ICON_SAVE                  "/assets/icons/bookmarks.bin"
#define ACTIVITY_MARGIN            8
#define ACTIVITY_BUTTON_H          36
#define ACTIVITY_GAP               6
#define ACTIVITY_DETAIL_SIZE       80U
#define RECORD_DETAILS_PREFIX      "Record details   /   "
#define RESULT_ACTION_COUNT        2
#define NAME_STYLE_WIDTH_PERCENT   55
#define TUNE_TEXT_SIZE             20U
#define TUNE_COARSE_HZ             500
#define TUNE_COARSE_PERMILLE       10
#define TUNE_COARSE_TICKS          10
#define TENTHS_PER_PERCENT         10U
#define RAW_PROGRESS_PERCENT       100U
#define RAW_PAIR_REPORT_LINES      18U
#define ARCHIVE_PATH_ROWS          2
_Static_assert(RAW_PAIR_REPORT_LINES + ARCHIVE_PATH_ROWS <= MENU_COMP_MAX_ITEMS,
               "Both RAW summaries must fit on one report screen");
#define ICON_EDIT "/assets/icons/edit.bin"

static const char *TAG = "RFID_UI";
static const char *const s_name_styles[RFID_NAME_COUNT] = {
    "Token", "Date last", "Date first", "Words last", "Words first"};

typedef enum {
  RFID_VIEW_HOME,
  RFID_VIEW_READ,
  RFID_VIEW_FILES,
  RFID_VIEW_MANUAL,
  RFID_VIEW_RECORD,
  RFID_VIEW_WRITE,
  RFID_VIEW_JOB,
  RFID_VIEW_RESULT,
  RFID_VIEW_EXTRA,
  RFID_VIEW_REPORT,
  RFID_VIEW_TUNE,
  RFID_VIEW_TUNING,
  RFID_VIEW_PROTOCOLS,
  RFID_VIEW_PATHS,
  RFID_VIEW_PATH,
  RFID_VIEW_REVIEW,
  RFID_VIEW_FAVORITES,
  RFID_VIEW_COUNT
} rfid_view_t;

typedef enum {
  EXTRA_READ_ASK,
  EXTRA_READ_PSK,
  EXTRA_SIGNAL_ASK,
  EXTRA_SIGNAL_PSK,
  EXTRA_SAVE_ASK,
  EXTRA_SAVE_PSK,
  EXTRA_CONFIG,
  EXTRA_FIELD,
  EXTRA_TUNE,
  EXTRA_RAW,
  EXTRA_SEARCH,
  EXTRA_CREATE_FOLDER,
  EXTRA_FAVORITES,
  EXTRA_ARCHIVE,
  EXTRA_EM4305_READ,
  EXTRA_EM4305_WRITE,
  EXTRA_RAW_CAPTURE_ASK,
  EXTRA_RAW_CAPTURE_PSK,
  EXTRA_RAW_EMULATE,
  EXTRA_COUNT
} rfid_extra_action_t;
_Static_assert(EXTRA_COUNT <= MENU_COMP_MAX_ITEMS, "Extra actions must fit the menu");

typedef enum {
  PATH_INFO,
  PATH_OPEN,
  PATH_MOVE,
  PATH_FAVORITE,
  PATH_RENAME,
  PATH_DELETE,
  PATH_COUNT
} rfid_path_action_t;

typedef enum {
  REVIEW_CANCEL,
  REVIEW_SUBJECT,
  REVIEW_SOURCE,
  REVIEW_TARGET,
  REVIEW_CONFIRM,
  REVIEW_COUNT
} rfid_review_row_t;

typedef enum {
  TUNE_ACTION,
  TUNE_FREQUENCY,
  TUNE_DUTY,
  TUNE_STEP,
  TUNE_DIVIDER,
  TUNE_HIGH,
  TUNE_ESTIMATED_HZ,
  TUNE_ESTIMATED_DUTY,
  TUNE_APPLIED,
  TUNE_APPLIED_DUTY,
  TUNE_TIMER_HZ,
  TUNE_TIMER_DUTY,
  TUNE_EDGES,
  TUNE_WINDOWS,
  TUNE_ROW_COUNT
} rfid_tune_row_t;

typedef enum {
  TUNE_PLUS_COARSE,
  TUNE_PLUS_FINE,
  TUNE_MINUS_FINE,
  TUNE_MINUS_COARSE,
  TUNE_STEP_COUNT
} rfid_tune_step_t;

typedef struct {
  char (*cursors)[RFID_FILE_NAME_SIZE];
  uint16_t capacity;
  uint16_t page;
} rfid_folder_history_t;

typedef struct rfid_search_cursor {
  struct rfid_search_cursor *previous;
  rfid_file_path_t path;
} rfid_search_cursor_t;

static lv_obj_t *s_screen;
static lv_timer_t *s_timer;
static lv_obj_t *s_job_title, *s_job_protocol, *s_job_detail;
static button_ui_t s_job_button, s_retry_button;
EXT_RAM_BSS_ATTR static menu_component_t s_menu;
EXT_RAM_BSS_ATTR static rfid_service_snapshot_t s_status;
EXT_RAM_BSS_ATTR static rfid_file_page_t s_files;
EXT_RAM_BSS_ATTR static char s_folder[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_pending_folder[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_pending_query[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static char s_query[RFID_FILE_NAME_SIZE];
EXT_RAM_BSS_ATTR static rfid_file_paths_t s_paths;
EXT_RAM_BSS_ATTR static rfid_file_path_t s_selected_path;
EXT_RAM_BSS_ATTR static char s_review_destination[RFID_FILE_NAME_SIZE];
static rfid_path_action_t s_review_action;
static rfid_view_t s_path_origin;
static bool s_is_path_change;
static bool s_is_folder_unconfirmed;
static rfid_file_favorite_query_t s_pending_favorite;
static uint8_t s_favorite_position, s_favorite_total;
static rfid_search_cursor_t *s_search_cursor;
static uint16_t s_search_page, s_requested_page;
static char (*s_cursors)[RFID_FILE_NAME_SIZE];
static uint16_t s_cursor_capacity;
EXT_RAM_BSS_ATTR static rfid_folder_history_t s_parents[FOLDER_DEPTH_LIMIT];
static uint8_t s_depth;
static rfid_protocol_record_t s_record, s_pending_record;
static rfid_service_read_activity_t s_read_summary;
static uint32_t s_event_number;
static bool s_is_edited;
static bool s_is_unchanged_name;
static rfid_name_style_t s_name_style;
static rfid_protocol_id_t s_job_protocol_id, s_signal_mode, s_record_reader;
static bool s_refresh_files, s_has_page, s_from_files, s_is_archive;
static bool s_can_inspect_file;
static bool s_is_raw_browser;
static bool s_is_file_launch;
static uint32_t s_prepare_ticket;
static rfid_view_t s_view, s_job_origin, s_record_origin;
static int s_selection[RFID_VIEW_COUNT];
static uint32_t s_ticket, s_generation, s_success_at;
static bool s_is_return_pending, s_open_after_list, s_requires_file;
static bool s_is_write_unknown;
static uint16_t s_page, s_pending_page;
static rfid_service_drive_t s_drive;
static rfid_tune_step_t s_step;
static bool s_waiting_for_setting;
static bool s_is_adjustment_new;
static rfid_protocol_id_t s_read_protocol, s_manual_protocol, s_pending_protocol;
static rfid_view_t s_picker_origin;
static int s_protocol_start;
static bool s_is_open, s_is_job_active, s_has_completed, s_has_file, s_has_layout_error;
static char s_name[RFID_FILE_NAME_SIZE], s_pending_name[RFID_FILE_NAME_SIZE], s_hex[HEX_SIZE];
static rfid_service_request_t s_pending_em4305;
static bool s_has_pending_em4305;

static bool library_check_pending(void);
static const char *refusal_message(esp_err_t error, bool has_path);
static bool submit(rfid_service_request_t *request, rfid_view_t origin);
static void clear_history(void);
static void clear_search(void);
static void search_submit(const char *text, void *context);
static void open_search(void);
static void select_match(int index);
static void folder_submit(const char *text, void *context);
static void path_rename_submit(const char *text, void *context);
static void review_change(rfid_path_action_t action, const char *destination);
static void review_action(int index);
static void favorite_action(rfid_favorite_action_t action, uint8_t page);
static void accept_favorites(const rfid_file_favorites_t *favorites);
static void select_favorite(int index);
static bool can_locate_raw(void);
static void path_action(int index);
static esp_err_t accept_search(const rfid_file_paths_t *paths);
static void build_view(rfid_view_t view);
static void paint_tuning(void);
static void change_tuning(int index, int direction);
static void activate(int index);
static void input(const input_event_t *event, void *context);
static void tick(lv_timer_t *timer);
static void protocol_confirm(bool confirmed);
static void write_confirm(bool confirmed);
static void delete_confirm(bool confirmed);
static void edit_confirm(bool confirmed);
static bool is_read_result(void);
static void open_name_editor(bool is_rename, const char *name);
static void open_report_editor(const char *stem);
static void em4305_read_submit(const char *text, void *context);
static void em4305_write_submit(const char *text, void *context);
static void em4305_write_confirm(bool confirmed);
static void raw_capture_submit(const char *text, void *context);
static void raw_emulate_submit(const char *text, void *context);
static void paint_read_result(void);
static void secondary_action(bool is_file);
static void inspect_failed_file(void);
static void paint_job(void);
static void browse_events(bool is_previous);
static void finish_job(void);
static void retry_prompt(void);
static void retry_confirm(bool confirmed);
static void discard_confirm(bool confirmed);
static void clear_record(void);
static void release_result(void);

void ui_rfid_menu_stop(void) {
  if (!s_is_open)
    return;
  s_is_open = false;
  ++s_generation;
  if (s_prepare_ticket) {
    (void)rfid_service_detach(s_prepare_ticket);
    s_prepare_ticket = 0;
  }
  release_result();
  clear_history();
  clear_search();
  memset(s_folder, 0, sizeof(s_folder));
  memset(s_pending_folder, 0, sizeof(s_pending_folder));
  s_has_pending_em4305 = false;
  s_files = (rfid_file_page_t){0};
  s_pending_protocol = RFID_PROTOCOL_AUTO;
  if (s_timer) {
    lv_timer_delete(s_timer);
    s_timer = NULL;
  }
  if (msgbox_is_owned(write_confirm) || msgbox_is_owned(delete_confirm) ||
      msgbox_is_owned(edit_confirm) || msgbox_is_owned(retry_confirm) ||
      msgbox_is_owned(discard_confirm) || msgbox_is_owned(protocol_confirm) ||
      msgbox_is_owned(em4305_write_confirm))
    msgbox_close();
}

void ui_rfid_menu_open(void) {
  ui_rfid_menu_stop();
  s_is_open = true;
  ++s_generation;
  s_ticket = 0;
  s_is_job_active = false;
  s_has_completed = false;
  s_has_file = false;
  s_refresh_files = false;
  s_from_files = s_is_file_launch;
  s_is_archive = false;
  s_can_inspect_file = false;
  s_folder[0] = 0;
  s_pending_folder[0] = 0;
  s_has_page = false;
  s_name[0] = '\0';
  s_has_pending_em4305 = false;
  s_page = 0;
  s_files = (rfid_file_page_t){0};
  s_read_protocol = RFID_PROTOCOL_AUTO;
  s_manual_protocol = RFID_PROTOCOL_EM4100;
  s_name_style = RFID_NAME_TOKEN;
  s_pending_protocol = RFID_PROTOCOL_AUTO;
  s_drive = (rfid_service_drive_t){.frequency_hz = LF_RFID_NOMINAL_HZ,
                                   .duty_permille = LF_RFID_DEFAULT_DUTY_PERMILLE};
  s_step = TUNE_PLUS_COARSE;
  memset(s_selection, 0, sizeof(s_selection));
  memset(&s_record, 0, sizeof(s_record));
  s_record.length = rfid_protocol_info(RFID_PROTOCOL_EM4100)->data_size;
  s_hex[0] = '\0';
  s_timer = lv_timer_create(tick, REFRESH_MS, NULL);
  if (!s_timer)
    ESP_LOGE(TAG, "Cannot create RFID refresh timer");
  build_view(RFID_VIEW_HOME);
  if (!s_is_open)
    return;
  if (!s_timer) {
    notify(NOTIFY_WARNING, "RFID unavailable: no refresh timer");
  } else if (!s_from_files) {
    const rfid_service_request_t request = {.client = RFID_CLIENT_UI,
                                            .operation = RFID_OPERATION_PREPARE,
                                            .protocol = RFID_PROTOCOL_AUTO};
    esp_err_t error = rfid_service_start(&request, &s_prepare_ticket);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Library check refused: %s", esp_err_to_name(error));
      led_signal_warning();
      notify(NOTIFY_WARNING, refusal_message(error, true));
    }
  }
}

bool ui_rfid_menu_open_file(const char *folder, const char *entry, bool is_archive) {
  // Files releases its directory page synchronously inside ui_switch_screen.
  rfid_service_request_t request = {.operation =
                                        is_archive ? RFID_OPERATION_FILE_INFO : RFID_OPERATION_LOAD,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .is_archive = is_archive};
  if (rfid_file_entry_folder(folder, request.folder, sizeof(request.folder)) != ESP_OK ||
      rfid_file_entry_name(entry, request.name, sizeof(request.name)) != ESP_OK)
    return false;
  if (is_archive && !rfid_text_folder_is_writable(request.folder))
    return false;
  if (rfid_text_raw_name_is_valid(request.name))
    request.operation = RFID_OPERATION_RAW_ANALYZE;
  uint32_t generation = s_generation;
  s_is_file_launch = true;
  ui_switch_screen(SCREEN_RFID_MENU);
  s_is_file_launch = false;
  if (generation == s_generation)
    return false;
  s_is_archive = is_archive;
  strcpy(s_folder, request.folder);
  if (s_is_open)
    (void)submit(&request, RFID_VIEW_FILES);
  return true;
}

static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) != s_screen)
    return;
  ui_rfid_menu_stop();
  s_screen = NULL;
}

static void clicked(lv_event_t *event) {
  if (!s_is_open || keyboard_is_open() || msgbox_is_open() || ui_input_is_locked())
    return;
  if (s_view == RFID_VIEW_JOB || is_read_result()) {
    lv_obj_t *button = lv_event_get_current_target(event);
    if (button == s_retry_button.obj && is_read_result())
      retry_prompt();
    else if (button == s_retry_button.obj && s_can_inspect_file)
      inspect_failed_file();
    else if (button == s_job_button.obj)
      finish_job();
    else if (button == lv_obj_get_parent(s_job_detail))
      browse_events(true);
    return;
  }
  if (s_view == RFID_VIEW_FILES && !s_menu.item_count) {
    activate(0);
    return;
  }
  int index = (int)(uintptr_t)lv_event_get_user_data(event) - 1;
  if (index < 0 || index >= s_menu.item_count)
    return;
  menu_component_select(&s_menu, index);
  activate(index);
}

// The stock LVGL fonts omit accented country names and extended FatFS characters.
static lv_obj_tree_walk_res_t extend_font(lv_obj_t *object, void *context) {
  (void)context;
  if (!lv_obj_check_type(object, &lv_label_class) &&
      !lv_obj_check_type(object, &lv_textarea_class)) {
    return LV_OBJ_TREE_WALK_NEXT;
  }
  const lv_font_t *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
  if (font == &lv_font_montserrat_12) {
    lv_obj_set_style_text_font(object, &s_rfid_font_12, LV_PART_MAIN);
  } else if (font == &lv_font_montserrat_14) {
    lv_obj_set_style_text_font(object, &s_rfid_font_14, LV_PART_MAIN);
  }
  return LV_OBJ_TREE_WALK_NEXT;
}

void ui_rfid_menu_apply_text_font(lv_obj_t *root, const char *text) {
  if (!root || !text)
    return;
  // LV_LABEL_LONG_DOT may already have shortened the label by the time it gets focus.
  while (*text && (uint8_t)*text < UTF8_CONTINUATION_MIN)
    ++text;
  if (*text)
    lv_obj_tree_walk(root, extend_font, NULL);
}

static void bind_row(lv_obj_t *item) {
  if (item == NULL ||
      lv_obj_add_event_cb(item, clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)s_menu.item_count) ==
          NULL) {
    s_has_layout_error = true;
    return;
  }
  lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
}

static void row(const char *label, const char *value) {
  lv_obj_t *item = value ? menu_component_add_selector(&s_menu, NULL, label, value)
                         : menu_component_add_item(&s_menu, NULL, label);
  ui_rfid_menu_apply_text_font(item, label);
  bind_row(item);
}

static void file_row(const char *name, const char *detail, bool is_folder) {
  lv_obj_t *item =
      menu_component_add_file(&s_menu, is_folder ? FILE_ICON_FOLDER : FILE_ICON_RFID, name, detail);
  ui_rfid_menu_apply_text_font(item, name);
  if (detail)
    ui_rfid_menu_apply_text_font(item, detail);
  bind_row(item);
}

static void displayed_file(char *out_name) {
  snprintf(out_name, FILE_DISPLAY_SIZE, "%s%s%s", s_folder, *s_folder ? "/" : "", s_name);
}

static void file_actions(int index) {
  if (*s_folder)
    index--;
  if (s_refresh_files || index < 0 || index >= s_files.count || s_files.is_folder[index])
    return;
  strcpy(s_selected_path.folder, s_folder);
  strcpy(s_selected_path.name, s_files.names[index]);
  s_path_origin = RFID_VIEW_FILES;
  s_selection[RFID_VIEW_PATH] = 0;
  build_view(RFID_VIEW_PATH);
}

static void held_file(lv_event_t *event) {
  if (!s_is_open || s_view != RFID_VIEW_FILES || keyboard_is_open() || msgbox_is_open() ||
      ui_input_is_locked())
    return;
  int index = (int)(uintptr_t)lv_event_get_user_data(event) - 1;
  if (index < 0 || index >= s_menu.item_count)
    return;
  lv_indev_t *device = lv_indev_active();
  if (device)
    lv_indev_wait_release(device);
  menu_component_select(&s_menu, index);
  file_actions(index);
}

static bool deletion_preview(char *out_text) {
  const rfid_protocol_info_t *info = rfid_protocol_info(s_record.protocol);
  size_t length = strnlen(s_hex, sizeof(s_hex));
  if (!s_has_file || !info || !length || length != info->data_size * HEX_PER_BYTE ||
      length != s_record.length * HEX_PER_BYTE)
    return false;
  size_t used = 0;
  for (size_t i = 0; i < s_record.length && i < DELETE_PREVIEW_BYTES; i++) {
    if (i)
      out_text[used++] = ' ';
    memcpy(out_text + used, s_hex + i * HEX_PER_BYTE, HEX_PER_BYTE);
    used += HEX_PER_BYTE;
  }
  strcpy(out_text + used, s_record.length > DELETE_PREVIEW_BYTES ? " ..." : "");
  return true;
}

static void confirm_file_change(bool is_delete) {
  char path[FILE_DISPLAY_SIZE], label[RFID_PROTOCOL_LABEL_SIZE], prompt[FILE_PROMPT_SIZE];
  displayed_file(path);
  char preview[DELETE_PREVIEW_SIZE] = {0};
  if (rfid_protocol_label(s_record.protocol, label, sizeof(label)) != ESP_OK ||
      (is_delete && !deletion_preview(preview))) {
    ESP_LOGW(TAG, "Missing context for saved record");
    led_signal_warning();
    notify(NOTIFY_WARNING, "Open the record again");
    return;
  }
  snprintf(prompt,
           sizeof(prompt),
           "%s\n%s\n%s%s%s",
           is_delete ? "Delete saved file?" : "Replace saved data?",
           path,
           label,
           is_delete ? "\n" : "",
           preview);
  msgbox_open_ex(is_delete ? LV_SYMBOL_TRASH : LV_SYMBOL_WARNING,
                 prompt,
                 is_delete ? "Delete" : "Save",
                 "Cancel",
                 is_delete ? delete_confirm : edit_confirm,
                 false);
  ui_rfid_menu_apply_text_font(s_screen, path);
}

static void encode_hex(void) {
  for (uint8_t i = 0; i < s_record.length; i++)
    snprintf(s_hex + i * HEX_PER_BYTE, sizeof(s_hex) - i * HEX_PER_BYTE, "%02X", s_record.data[i]);
}

static const char *stage_name(rfid_stage_t stage) {
  static const char *const names[RFID_STAGE_COUNT] = {"Idle",
                                                      "Starting",
                                                      "Reading",
                                                      "Emulating",
                                                      "Writing",
                                                      "Verifying",
                                                      "Stopping",
                                                      "Completed",
                                                      "Cancelled",
                                                      "Failed"};
  return stage < RFID_STAGE_COUNT ? names[stage] : "Unknown";
}

static bool is_read_result(void) {
  return s_view == RFID_VIEW_RESULT && s_is_open && !s_has_file && !s_is_job_active;
}

static const rfid_service_read_activity_t *read_history(void) {
  if (is_read_result())
    return s_read_summary.event_count ? &s_read_summary : NULL;
  if (s_status.operation != RFID_OPERATION_READ || !s_status.read_activity.event_count ||
      s_status.cleanup_error || s_status.stage == RFID_STAGE_STOPPING)
    return NULL;
  return &s_status.read_activity;
}

static bool paint_event(const rfid_service_read_activity_t *activity) {
  if (!s_event_number || !activity)
    return false;
  uint32_t before = activity->event_count - rfid_service_history_size(activity);
  if (s_event_number <= before || s_event_number > activity->event_count) {
    s_event_number = 0;
    return false;
  }
  uint8_t event = activity->events[s_event_number - before - 1];
  char detail[ACTIVITY_DETAIL_SIZE];
  snprintf(detail,
           sizeof(detail),
           "Event %lu / %lu\n%s\nUp / Down or tap to browse",
           (unsigned long)s_event_number,
           (unsigned long)activity->event_count,
           rfid_service_event_label(event));
  lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  lv_label_set_text(s_job_detail, detail);
  return true;
}

static void paint_read_summary(void) {
  const rfid_service_read_activity_t *activity = &s_read_summary;
  if (paint_event(activity))
    return;
  char detail[ACTIVITY_DETAIL_SIZE + RFID_PROTOCOL_BRIEF_SIZE];
  char brief[RFID_PROTOCOL_BRIEF_SIZE];
  if (rfid_protocol_display_summary(&s_record, brief, sizeof(brief)) != ESP_OK) {
    snprintf(brief, sizeof(brief), "%s", "Description unavailable");
  } else if (s_record.protocol == RFID_PROTOCOL_FDX_B && ui_screen_w() < ui_screen_h()) {
    // Keep the full temperature on the second line in portrait.
    char *id = strchr(brief, '-');
    char *separator = id ? strchr(id, ' ') : NULL;
    if (separator)
      *separator = '\n';
  }
  snprintf(detail,
           sizeof(detail),
           "%s\n%u bytes   ASK %u   PSK %u\nSignals %lu   Candidates %u",
           brief,
           s_record.length,
           activity->ask_starts,
           activity->psk_starts,
           (unsigned long)activity->signal_starts,
           activity->candidate_starts);
  lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  lv_label_set_text(s_job_detail, detail);
}

static void browse_events(bool is_previous) {
  const rfid_service_read_activity_t *activity = read_history();
  if (!activity)
    return;
  uint32_t first = activity->event_count - rfid_service_history_size(activity) + 1;
  if (is_previous) {
    if (!s_event_number)
      s_event_number = activity->event_count;
    else
      s_event_number = s_event_number <= first ? 0 : s_event_number - 1;
  } else {
    if (!s_event_number)
      s_event_number = first;
    else
      s_event_number = s_event_number >= activity->event_count ? 0 : s_event_number + 1;
  }
  if (is_read_result())
    paint_read_summary();
  else
    paint_job();
}

static void paint_read_result(void) {
  char label[RFID_PROTOCOL_LABEL_SIZE];
  if (rfid_protocol_label(s_record.protocol, label, sizeof(label)) != ESP_OK) {
    snprintf(label, sizeof(label), "%s", rfid_protocol_info(s_record.protocol)->name);
  }
  lv_label_set_text(s_job_title, s_is_edited ? "Edited record" : "Read complete");
  lv_label_set_text(s_job_protocol, label);
  lv_label_set_long_mode(s_job_protocol, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_set_width(s_job_protocol, ui_screen_w() - ACTIVITY_MARGIN * 4);
  lv_obj_set_style_text_align(s_job_protocol, LV_TEXT_ALIGN_CENTER, 0);
  paint_read_summary();
  button_ui_set_text(&s_job_button, "More");
  ui_chrome_footer_set_text(s_menu.footer,
                            read_history() ? "UP events   OK more   BACK exit"
                                           : "LEFT retry   OK more   BACK exit");
  secondary_action(false);
}

static void secondary_action(bool is_file) {
  if (s_retry_button.obj)
    return;
  int width = (ui_screen_w() - ACTIVITY_MARGIN * 2 - ACTIVITY_GAP) / RESULT_ACTION_COUNT;
  int top = ui_screen_h() - UI_CHROME_FOOTER_H - ACTIVITY_MARGIN - ACTIVITY_BUTTON_H;
  s_retry_button = button_ui_create(
      s_screen, width, ACTIVITY_BUTTON_H, is_file ? "File info" : "Retry", NULL, NULL);
  if (!s_retry_button.obj ||
      !lv_obj_add_event_cb(s_retry_button.obj, clicked, LV_EVENT_CLICKED, NULL)) {
    if (s_retry_button.obj)
      lv_obj_delete(s_retry_button.obj);
    s_retry_button = (button_ui_t){0};
    ESP_LOGW(TAG, "Secondary touch button unavailable");
    led_signal_warning();
    notify(NOTIFY_WARNING, is_file ? "Left for file info" : "Press Left to retry");
    return;
  }
  lv_obj_set_pos(s_retry_button.obj, ACTIVITY_MARGIN, top);
  lv_obj_set_width(s_job_button.obj, width);
  lv_obj_set_pos(s_job_button.obj, ACTIVITY_MARGIN + width + ACTIVITY_GAP, top);
}

static bool has_name_conflict(void) {
  if (s_is_path_change || !s_has_completed || s_status.stage != RFID_STAGE_FAILED ||
      s_status.cleanup_error)
    return false;
  if (s_status.operation == RFID_OPERATION_SIGNAL) {
    return s_status.error == RFID_FILE_ERR_REPORT_IN_USE &&
           rfid_text_name_is_valid(s_pending_name, true);
  }
  return (s_status.operation == RFID_OPERATION_SAVE ||
          s_status.operation == RFID_OPERATION_RENAME) &&
         s_status.error == RFID_FILE_ERR_NAME_IN_USE;
}

static const char *refusal_message(esp_err_t error, bool has_path) {
  if (error == ESP_ERR_INVALID_STATE)
    return "RFID busy";
  if (error == ESP_ERR_NO_MEM)
    return "Not enough memory";
  if (error == ESP_ERR_NOT_SUPPORTED && has_path)
    return "Try an ASCII filename";
  return esp_err_to_name(error);
}

static void paint_job(void) {
  if (is_read_result()) {
    paint_read_result();
    return;
  }
  char progress[ACTIVITY_DETAIL_SIZE];
  rfid_operation_t op = s_status.operation;
  bool has_progress = rfid_service_is_raw_analysis(op) && s_status.stage == RFID_STAGE_STARTING &&
                      s_status.raw.size;
  lv_label_set_text(s_job_title, has_progress ? "Checking file" : stage_name(s_status.stage));
  bool is_done = s_status.stage == RFID_STAGE_DONE;
  const char *label = "microSD";
  if (s_status.has_record && is_done) {
    label = rfid_protocol_info(s_status.record.protocol)->name;
  } else if (op == RFID_OPERATION_READ || op == RFID_OPERATION_SIGNAL) {
    if (s_status.read_flags & RFID_READ_AUTO) {
      label = s_status.read_flags & RFID_READ_PSK ? "PSK  2/2" : "ASK  1/2";
    } else if (s_job_protocol_id == RFID_PROTOCOL_AUTO)
      label = "Automatic ASK / PSK";
    else if (s_job_protocol_id == RFID_PROTOCOL_ASK)
      label = "ASK only";
    else if (s_job_protocol_id == RFID_PROTOCOL_PSK)
      label = "PSK only";
    else
      label = rfid_protocol_info(s_job_protocol_id)->name;
  } else if (op == RFID_OPERATION_INFO) {
    label = "Record details";
  } else if (op == RFID_OPERATION_FILE_INFO) {
    label = "File information";
  } else if (op == RFID_OPERATION_SEARCH) {
    label = s_is_archive ? "Browse archive" : "Search library";
  } else if (op == RFID_OPERATION_FAVORITES) {
    label = "Favorites";
  } else if (rfid_service_is_raw_change(op)) {
    label = op == RFID_OPERATION_RAW_RENAME ? "Rename RAW file" : "Delete RAW file";
  } else if (s_is_path_change && op != RFID_OPERATION_MOVE) {
    label = op == RFID_OPERATION_RENAME ? "Rename file" : "Delete file";
  } else if (rfid_service_is_organization(op)) {
    label = op == RFID_OPERATION_MOVE ? "Move file" : "New folder";
  } else if (op == RFID_OPERATION_RAW_PAIR) {
    label = "RAW pair";
    if (!is_done && s_status.raw.part == RFID_RAW_PART_ASK)
      label = "ASK  1/2";
    if (!is_done && s_status.raw.part == RFID_RAW_PART_PSK)
      label = "PSK  2/2";
  } else if (rfid_service_is_raw(op)) {
    label = rfid_service_is_listing(op) ? "RAW files" : "RAW analysis";
  } else if (op == RFID_OPERATION_LAYOUT) {
    label = "Memory plan";
  } else if (op == RFID_OPERATION_CONFIG) {
    label = "EM4305 config";
  } else if (op == RFID_OPERATION_EM4305_READ || op == RFID_OPERATION_EM4305_WRITE) {
    label = op == RFID_OPERATION_EM4305_READ ? "EM4305 read" : "EM4305 write";
  } else if (op == RFID_OPERATION_RAW_CAPTURE || op == RFID_OPERATION_RAW_EMULATE) {
    label = op == RFID_OPERATION_RAW_CAPTURE ? "RAW capture" : "RAW replay";
  } else if (op == RFID_OPERATION_FIELD) {
    label = "External field";
  } else if (op == RFID_OPERATION_TUNE) {
    label = "Carrier tuning";
  } else if (op == RFID_OPERATION_WRITE && (s_status.write_submitted || s_is_write_unknown) &&
             !s_status.active) {
    label = "Tag unverified";
  } else if (op == RFID_OPERATION_WRITE || op == RFID_OPERATION_EMULATE) {
    label = rfid_protocol_info(s_record.protocol)->name;
  }
  lv_label_set_text(s_job_protocol, label);
  if (s_status.cleanup_error) {
    snprintf(progress, sizeof(progress), "Cleanup: %s", esp_err_to_name(s_status.cleanup_error));
  } else if ((op == RFID_OPERATION_LOAD || rfid_service_is_file_report(op)) && !s_status.ticket &&
             s_status.stage == RFID_STAGE_FAILED) {
    snprintf(progress, sizeof(progress), "%s", refusal_message(s_status.error, true));
  } else if (op == RFID_OPERATION_WRITE && s_status.stage == RFID_STAGE_STOPPING) {
    snprintf(progress, sizeof(progress), "Waiting for release");
  } else if (op == RFID_OPERATION_WRITE && s_status.stage == RFID_STAGE_FAILED) {
    const char *reason = esp_err_to_name(s_status.error);
    if (s_is_write_unknown)
      reason = "Write outcome unknown";
    else if (s_status.error == ESP_ERR_TIMEOUT)
      reason = "Write timed out";
    else if (!s_status.write_submitted && s_status.error == ESP_ERR_NOT_SUPPORTED) {
      reason = "Target unsupported";
    } else if (s_status.has_record && s_status.error == ESP_ERR_INVALID_RESPONSE) {
      reason = "Readback mismatch";
    }
    bool may_have_changed = s_status.write_submitted || s_is_write_unknown;
    snprintf(progress,
             sizeof(progress),
             "%s\n%s",
             reason,
             may_have_changed ? "Tag may have changed" : "No write submitted");
    lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  } else if (has_name_conflict()) {
    snprintf(progress, sizeof(progress), "Name already in use");
  } else if (!s_is_path_change && (op == RFID_OPERATION_RENAME || op == RFID_OPERATION_DELETE) &&
             s_status.stage == RFID_STAGE_FAILED && s_status.error == ESP_ERR_INVALID_RESPONSE) {
    snprintf(progress, sizeof(progress), "Check favorites index");
  } else if (!s_is_path_change && (op == RFID_OPERATION_SAVE || op == RFID_OPERATION_RENAME) &&
             s_status.stage == RFID_STAGE_FAILED &&
             (s_status.error == ESP_ERR_INVALID_STATE || s_status.error == ESP_FAIL)) {
    snprintf(progress, sizeof(progress), "Check microSD");
  } else if (rfid_service_is_raw_analysis(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.raw.issue != RFID_RAW_ISSUE_NONE) {
    snprintf(progress,
             sizeof(progress),
             "%s\nOffset %lu bytes",
             rfid_text_raw_issue(s_status.raw.issue),
             (unsigned long)s_status.raw.offset);
    lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  } else if (has_progress) {
    uint32_t percent = s_status.raw.offset * RAW_PROGRESS_PERCENT / s_status.raw.size;
    snprintf(progress,
             sizeof(progress),
             "%lu%% checked\n%lu / %lu bytes",
             (unsigned long)percent,
             (unsigned long)s_status.raw.offset,
             (unsigned long)s_status.raw.size);
    lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  } else if (rfid_service_is_file_report(op) && s_status.stage == RFID_STAGE_FAILED) {
    const char *message = "Check file and microSD";
    if (s_status.error == ESP_ERR_NOT_SUPPORTED)
      message = "Unsupported version";
    if (s_status.error == ESP_ERR_INVALID_RESPONSE)
      message = op == RFID_OPERATION_FILE_INFO ? "Invalid file report" : "Invalid RAW file";
    if (s_status.error == ESP_ERR_INVALID_SIZE)
      message = op == RFID_OPERATION_FILE_INFO ? "Invalid size" : "Empty or over 4 MiB";
    if (s_status.error == ESP_ERR_NOT_FOUND) {
      message = "File not found";
      if (op == RFID_OPERATION_RAW_PAIR && s_status.raw.part == RFID_RAW_PART_ASK)
        message = "Missing .ask.raw";
      if (op == RFID_OPERATION_RAW_PAIR && s_status.raw.part == RFID_RAW_PART_PSK)
        message = "Missing .psk.raw";
    }
    if (s_status.error == ESP_ERR_NO_MEM)
      message = "Not enough memory";
    snprintf(progress, sizeof(progress), "%s", message);
  } else if (rfid_service_opens_record(op) && s_status.stage == RFID_STAGE_FAILED) {
    static const char *const issues[RFID_FILE_PROBLEM_COUNT] = {
        [RFID_FILE_PROBLEM_LEGACY] = "Legacy I40134 conversion required",
        [RFID_FILE_PROBLEM_VERSION] = "Unsupported version",
        [RFID_FILE_PROBLEM_PROTOCOL] = "Unknown protocol",
        [RFID_FILE_PROBLEM_SYNTAX] = "Invalid file format",
        [RFID_FILE_PROBLEM_LENGTH] = "Wrong data length",
        [RFID_FILE_PROBLEM_LEGACY_LENGTH] = "Wrong I40134 length",
        [RFID_FILE_PROBLEM_NUL] = "Embedded NUL",
        [RFID_FILE_PROBLEM_EDIT_PROTOCOL] = "Protocol mismatch"};
    const rfid_file_problem_t *problem = &s_status.file_problem;
    const char *message = esp_err_to_name(s_status.error);
    if (s_status.error == ESP_ERR_NOT_SUPPORTED)
      message = "Unsupported RFID file";
    if (s_status.error == ESP_ERR_INVALID_RESPONSE)
      message = "Invalid RFID file";
    if (s_status.error == ESP_ERR_INVALID_SIZE)
      message = "Invalid file size";
    if (s_status.error == ESP_ERR_NOT_FOUND)
      message = "File not found";
    if (problem->code && (unsigned)problem->code < RFID_FILE_PROBLEM_COUNT) {
      message = issues[problem->code];
    }
    if (problem->line) {
      lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
      snprintf(progress, sizeof(progress), "%s\nLine %u", message, (unsigned)problem->line);
    } else {
      snprintf(progress, sizeof(progress), "%s", message);
    }
  } else if (op == RFID_OPERATION_FAVORITES && s_status.stage == RFID_STAGE_FAILED) {
    const char *reason = "Check microSD";
    if (s_is_folder_unconfirmed)
      reason = "Check favorites first";
    else if (s_status.error == ESP_ERR_INVALID_RESPONSE)
      reason = "Check favorites index";
    else if (s_status.error == ESP_ERR_INVALID_SIZE)
      reason = "Pin or folder limit";
    else if (s_status.error == ESP_ERR_NOT_FOUND)
      reason = "File or page missing";
    else if (s_status.error == ESP_ERR_NO_MEM)
      reason = "Not enough memory";
    else if (s_status.error == ESP_ERR_NOT_ALLOWED)
      reason = "Already at edge";
    snprintf(progress, sizeof(progress), "%s", reason);
  } else if ((rfid_service_is_organization(op) || s_is_path_change) &&
             s_status.stage == RFID_STAGE_FAILED) {
    const char *reason = "Check microSD";
    if (s_is_folder_unconfirmed)
      reason = "Check library first";
    else if (s_status.error == ESP_ERR_INVALID_RESPONSE)
      reason = "Check favorites index";
    else if (s_status.error == ESP_ERR_NO_MEM)
      reason = "Not enough memory";
    else if (s_status.error == RFID_FILE_ERR_NAME_IN_USE)
      reason = "Destination in use";
    else if (s_status.error == ESP_ERR_NOT_FOUND)
      reason = "Missing file or folder";
    snprintf(progress, sizeof(progress), "%s", reason);
  } else if (op == RFID_OPERATION_SEARCH && s_status.stage == RFID_STAGE_FAILED) {
    const char *reason = "Check microSD";
    if (s_is_archive && s_status.error == ESP_ERR_NOT_FOUND)
      reason = "Archive not found";
    if (s_status.error == ESP_ERR_INVALID_RESPONSE)
      reason = "Invalid results";
    if (s_status.error == ESP_ERR_INVALID_SIZE)
      reason = "Too many entries";
    if (s_status.error == ESP_ERR_NO_MEM)
      reason = "Not enough memory";
    snprintf(progress, sizeof(progress), "%s", reason);
  } else if (rfid_service_is_listing(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.error == ESP_ERR_INVALID_RESPONSE) {
    snprintf(progress, sizeof(progress), "Invalid file list");
  } else if (rfid_service_is_listing(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.error == ESP_ERR_NOT_FOUND) {
    snprintf(progress,
             sizeof(progress),
             "%s",
             rfid_service_is_location(op) ? "Entry not found" : "Folder not found");
  } else if (rfid_service_is_location(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.error == ESP_ERR_NO_MEM) {
    snprintf(progress, sizeof(progress), "Not enough memory");
  } else if (rfid_service_is_listing(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.error == ESP_ERR_INVALID_SIZE) {
    snprintf(progress, sizeof(progress), "Over %u entries", RFID_FILE_SCAN_MAX);
  } else if (rfid_service_is_listing(op) && s_status.stage == RFID_STAGE_FAILED &&
             (s_status.error == ESP_ERR_INVALID_STATE || s_status.error == ESP_FAIL)) {
    snprintf(progress, sizeof(progress), "Check " RFID_FILE_DIRECTORY);
  } else if (op == RFID_OPERATION_CONFIG && s_status.stage == RFID_STAGE_FAILED &&
             (s_status.error == ESP_ERR_INVALID_RESPONSE || s_status.error == ESP_ERR_TIMEOUT)) {
    snprintf(progress,
             sizeof(progress),
             "%s",
             s_status.error == ESP_ERR_TIMEOUT ? "No reply in time" : "No verified reply");
  } else if ((rfid_service_is_measurement(op) || op == RFID_OPERATION_SIGNAL ||
              op == RFID_OPERATION_CONFIG) &&
             s_status.stage == RFID_STAGE_FAILED && s_status.error == LF_RFID_ERR_OUTPUT_HIGH) {
    snprintf(progress, sizeof(progress), "LF output high\nCheck GPIO2 and GPIO11");
    lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  } else if (op == RFID_OPERATION_SIGNAL && s_pending_name[0] &&
             s_status.stage == RFID_STAGE_FAILED &&
             (s_status.error == ESP_ERR_INVALID_STATE || s_status.error == ESP_FAIL)) {
    snprintf(progress, sizeof(progress), "Check LF and microSD");
  } else if (rfid_service_has_report(op) && s_status.stage == RFID_STAGE_FAILED &&
             s_status.error == ESP_ERR_INVALID_RESPONSE) {
    snprintf(progress, sizeof(progress), "No valid report");
  } else if (op == RFID_OPERATION_READ &&
             ((s_status.stage == RFID_STAGE_FAILED && s_status.error == ESP_ERR_TIMEOUT) ||
              (s_status.stage == RFID_STAGE_CANCELLED && !s_status.error))) {
    const rfid_service_read_activity_t *activity = &s_status.read_activity;
    const char *reason =
        s_status.stage == RFID_STAGE_CANCELLED ? "Operation stopped" : "Read timed out";
    snprintf(progress,
             sizeof(progress),
             "%s\nSignals %lu   Candidates %u",
             reason,
             (unsigned long)activity->signal_starts,
             activity->candidate_starts);
    lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
  } else if (s_status.error) {
    snprintf(progress, sizeof(progress), "%s", esp_err_to_name(s_status.error));
  } else if (!s_status.active && rfid_service_adjustment_pending(&s_status)) {
    snprintf(progress, sizeof(progress), "Last adjustment\nnot sampled");
  } else if (s_status.stage == RFID_STAGE_CANCELLED) {
    snprintf(progress,
             sizeof(progress),
             "%s",
             s_status.write_submitted ? "Tag may have changed" : "Operation stopped");
  } else if (rfid_service_is_location(op) && is_done) {
    unsigned position = s_status.files.position;
    snprintf(progress,
             sizeof(progress),
             "Page %u   Row %u",
             position / RFID_FILE_PAGE_SIZE + 1U,
             position % RFID_FILE_PAGE_SIZE + 1U);
  } else if (rfid_service_is_listing(op) && is_done) {
    snprintf(progress, sizeof(progress), "Files on page: %u", s_status.files.count);
  } else if (op == RFID_OPERATION_SIGNAL && is_done && s_pending_name[0]) {
    snprintf(progress, sizeof(progress), "Report saved on microSD");
  } else if (rfid_service_is_measurement(op)) {
    const rfid_service_field_t *field = &s_status.field;
    if (!field->windows) {
      snprintf(progress,
               sizeof(progress),
               "%s",
               op == RFID_OPERATION_FIELD ? "Passive detection" : "Starting");
    } else {
      snprintf(progress,
               sizeof(progress),
               "%s  %lu Hz\n%lu data edges",
               field->has_carrier ? "Present" : "Absent",
               (unsigned long)field->measured_hz,
               (unsigned long)field->data_edges);
    }
  } else if (op == RFID_OPERATION_READ && s_status.stage == RFID_STAGE_READING) {
    uint8_t flags = s_status.read_flags;
    const char *phase = flags & RFID_READ_CANDIDATE ? "Confirming"
                        : flags & RFID_READ_SIGNAL  ? "Signal detected"
                        : flags                     ? "Listening"
                                                    : "Settling";
    if (s_status.read_activity.signal_starts) {
      snprintf(progress,
               sizeof(progress),
               "%s\nPulses %lu   Signals %lu",
               phase,
               (unsigned long)s_status.pulses,
               (unsigned long)s_status.read_activity.signal_starts);
      lv_obj_set_style_text_font(s_job_detail, &lv_font_montserrat_12, 0);
    } else {
      snprintf(progress,
               sizeof(progress),
               "%s\n%lu pulses received",
               phase,
               (unsigned long)s_status.pulses);
    }
  } else if (op == RFID_OPERATION_READ || op == RFID_OPERATION_SIGNAL ||
             s_status.stage == RFID_STAGE_VERIFYING) {
    snprintf(progress, sizeof(progress), "%lu pulses received", (unsigned long)s_status.pulses);
  } else {
    const char *detail = "Please wait";
    if (rfid_service_is_listing(op))
      detail = "Checking files";
    if (op == RFID_OPERATION_RAW_ANALYZE)
      detail = is_done ? "Report ready" : "Analyzing file";
    if (op == RFID_OPERATION_RAW_PAIR)
      detail = is_done ? "Report ready" : "Checking both files";
    if (op == RFID_OPERATION_FILE_INFO)
      detail = is_done ? "Details ready" : "Checking file";
    if (rfid_service_is_location(op))
      detail = "Finding entry";
    if (op == RFID_OPERATION_SEARCH)
      detail = "Searching folders";
    if (op == RFID_OPERATION_FAVORITES)
      detail = "Checking favorites";
    if (op == RFID_OPERATION_CREATE_FOLDER)
      detail = is_done ? "Folder created" : "Creating folder";
    if (op == RFID_OPERATION_MOVE)
      detail = is_done ? "File moved" : "Moving file";
    if (op == RFID_OPERATION_SAVE)
      detail = is_done ? "File saved" : "Saving file";
    if (op == RFID_OPERATION_LOAD)
      detail = is_done ? "File loaded" : "Loading file";
    if (op == RFID_OPERATION_INFO)
      detail = is_done ? "Details ready" : "Analyzing record";
    if (op == RFID_OPERATION_LAYOUT)
      detail = is_done ? "Plan ready" : "Calculating layout";
    if (op == RFID_OPERATION_CONFIG)
      detail = is_done ? "Settings received" : "Reading settings";
    if (op == RFID_OPERATION_RENAME || op == RFID_OPERATION_RAW_RENAME) {
      if (s_is_unchanged_name)
        detail = is_done ? "Filename unchanged" : "Checking file";
      else
        detail = is_done ? "File renamed" : "Renaming file";
    }
    if (op == RFID_OPERATION_EDIT)
      detail = is_done ? "Changes saved" : "Saving changes";
    if (op == RFID_OPERATION_DELETE || op == RFID_OPERATION_RAW_DELETE)
      detail = is_done ? "File deleted" : "Deleting file";
    if (op == RFID_OPERATION_WRITE)
      detail = is_done ? "Readback verified" : "Keep tag in place";
    if (op == RFID_OPERATION_EMULATE && s_status.stage == RFID_STAGE_EMULATING) {
      detail = "Press OK to stop";
    }
    snprintf(progress, sizeof(progress), "%s", detail);
  }
  const rfid_service_read_activity_t *activity = read_history();
  if (!paint_event(activity))
    lv_label_set_text(s_job_detail, progress);
  if (s_can_inspect_file) {
    button_ui_set_text(&s_job_button, "Return");
    ui_chrome_footer_set_text(s_menu.footer, "LEFT file info   OK return");
    secondary_action(true);
    return;
  }
  if (has_name_conflict()) {
    button_ui_set_text(&s_job_button, "Edit name");
    ui_chrome_footer_set_text(s_menu.footer,
                              op == RFID_OPERATION_SIGNAL ? "OK edit   BACK return"
                                                          : "OK edit   BACK record");
    return;
  }
  if (s_is_return_pending) {
    if (op == RFID_OPERATION_DELETE || s_is_path_change) {
      button_ui_set_text(&s_job_button, "Files");
      ui_chrome_footer_set_text(s_menu.footer, "OK open   BACK files");
    } else if (op == RFID_OPERATION_WRITE) {
      button_ui_set_text(&s_job_button, "Targets");
      ui_chrome_footer_set_text(
          s_menu.footer, s_has_file ? "OK targets   BACK files" : "OK targets   BACK record");
    } else {
      button_ui_set_text(&s_job_button, "Review");
      ui_chrome_footer_set_text(s_menu.footer, "OK review   BACK files");
    }
    return;
  }
  button_ui_set_text(&s_job_button, s_is_job_active ? "Stop" : "Continue");
  const char *hint = s_is_job_active ? "OK stop   BACK cancel" : "OK continue   BACK return";
  if (activity)
    hint =
        s_is_job_active ? "UP events   OK stop   BACK cancel" : "UP events   OK next   BACK return";
  ui_chrome_footer_set_text(s_menu.footer, hint);
}

static bool build_activity(void) {
  s_event_number = 0;
  s_menu = (menu_component_t){.screen = s_screen};
  if (!ui_chrome_header(s_screen, "RFID activity", ICON_RFID))
    return false;
  s_menu.footer = ui_chrome_footer(s_screen, "OK stop   BACK cancel");
  int width = ui_screen_w() - ACTIVITY_MARGIN * 2;
  int height = ui_screen_h() - UI_CHROME_HEADER_H - UI_CHROME_FOOTER_H - ACTIVITY_BUTTON_H -
               ACTIVITY_MARGIN * 3;
  lv_obj_t *card = control_skin_card_create(s_screen, width, height);
  if (!card || !s_menu.footer)
    return false;
  lv_obj_set_pos(card, ACTIVITY_MARGIN, UI_CHROME_HEADER_H + ACTIVITY_MARGIN);
  lv_obj_set_style_pad_all(card, ACTIVITY_MARGIN, 0);
  lv_obj_set_style_pad_row(card, ACTIVITY_GAP, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_job_title = lv_label_create(card);
  s_job_protocol = lv_label_create(card);
  s_job_detail = lv_label_create(card);
  if (!s_job_title || !s_job_protocol || !s_job_detail)
    return false;
  lv_obj_set_style_text_font(s_job_title, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(s_job_title, current_theme.text_main, 0);
  lv_obj_set_style_text_color(s_job_protocol, current_theme.border_accent, 0);
  lv_obj_set_style_text_color(s_job_detail, current_theme.text_secondary, 0);
  lv_obj_set_width(s_job_detail, width - ACTIVITY_MARGIN * 2);
  lv_obj_set_style_text_align(s_job_detail, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(s_job_detail, LV_LABEL_LONG_WRAP);
  s_job_button = button_ui_create(s_screen, width, ACTIVITY_BUTTON_H, "Stop", NULL, NULL);
  if (!s_job_button.obj)
    return false;
  lv_obj_set_pos(s_job_button.obj,
                 ACTIVITY_MARGIN,
                 ui_screen_h() - UI_CHROME_FOOTER_H - ACTIVITY_MARGIN - ACTIVITY_BUTTON_H);
  button_ui_set_selected(&s_job_button, true);
  s_menu.items[0] = s_job_button.obj;
  s_menu.item_count = 1;
  s_retry_button = (button_ui_t){0};
  if (!lv_obj_add_event_cb(s_job_button.obj, clicked, LV_EVENT_CLICKED, NULL))
    return false;
  if (is_read_result() || s_status.operation == RFID_OPERATION_READ) {
    if (lv_obj_add_event_cb(card, clicked, LV_EVENT_CLICKED, NULL)) {
      lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    } else {
      ESP_LOGW(TAG, "Read event touch shortcut unavailable");
      led_signal_warning();
      notify(NOTIFY_WARNING, "Press Up for events");
    }
  }
  paint_job();
  return true;
}

static void error_input(const input_event_t *event, void *context) {
  (void)context;
  if (event->action == INPUT_ACTION_PRESS && event->button == INPUT_BTN_BACK)
    ui_switch_screen(s_from_files ? SCREEN_FILES : SCREEN_MENU);
}

static void layout_failed(void) {
  ui_rfid_menu_stop();
  ESP_LOGE(TAG, "Cannot build RFID view");
  ui_input_set_screen_handler(error_input, NULL);
  if (s_screen) {
    lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
    ui_screen_load_owned(&s_screen, s_screen);
  }
  notify(NOTIFY_WARNING, "RFID view unavailable. BACK to menu");
}

static void protocol_rows(void) {
  bool is_read = s_picker_origin == RFID_VIEW_READ;
  rfid_protocol_id_t current = is_read ? s_read_protocol : s_manual_protocol;
  s_selection[RFID_VIEW_PROTOCOLS] = 0;
  if (is_read && !s_protocol_start)
    row("Automatic ASK / PSK", NULL);
  for (int i = s_protocol_start;
       i < s_protocol_start + PROTOCOLS_PER_PAGE && i < RFID_PROTOCOL_COUNT;
       i++) {
    char label[RFID_PROTOCOL_LABEL_SIZE];
    if (rfid_protocol_label(i, label, sizeof(label)) != ESP_OK) {
      s_has_layout_error = true;
      return;
    }
    if (i == (int)current)
      s_selection[RFID_VIEW_PROTOCOLS] = s_menu.item_count;
    row(label, NULL);
  }
  row(s_protocol_start ? "Previous page" : "Next page", NULL);
  menu_component_set_hint(&s_menu, "L/R page   OK select   BACK cancel");
}

static bool can_analyze_pair(void) {
  return (s_status.operation == RFID_OPERATION_FILE_INFO ||
          s_status.operation == RFID_OPERATION_RAW_ANALYZE) &&
         rfid_text_raw_part(s_pending_name) != RFID_RAW_PART_NONE;
}

static void build_view(rfid_view_t view) {
  if (view == RFID_VIEW_FILES && s_from_files) {
    ui_switch_screen(SCREEN_FILES);
    return;
  }
  lv_obj_t *next = ui_chrome_screen_create();
  if (!next) {
    layout_failed();
    return;
  }
  if (s_screen) {
    s_selection[s_view] = menu_component_get_selected(&s_menu);
    lv_obj_t *old = s_screen;
    s_screen = NULL;
    lv_obj_delete(old);
  }
  s_view = view;
  s_has_layout_error = false;
  s_screen = next;
  const char *title = "RFID";
  char search_title[ACTIVITY_DETAIL_SIZE];
  if (view == RFID_VIEW_READ)
    title = "Read RFID";
  else if (view == RFID_VIEW_FILES)
    title = s_is_raw_browser ? "RAW files" : "Saved RFID";
  else if (view == RFID_VIEW_MANUAL)
    title = "Add manually";
  else if (view == RFID_VIEW_PROTOCOLS)
    title = s_protocol_start ? "Protocol 2/2" : "Protocol 1/2";
  else if (view == RFID_VIEW_RECORD)
    title = "RFID record";
  else if (view == RFID_VIEW_WRITE)
    title = "Write RFID";
  else if (view == RFID_VIEW_EXTRA)
    title = "Extra actions";
  else if (view == RFID_VIEW_PATHS) {
    snprintf(search_title,
             sizeof(search_title),
             "%s   Page %u",
             s_is_archive ? "Archive" : "Results",
             (unsigned)s_search_page + 1U);
    title = search_title;
  } else if (view == RFID_VIEW_PATH)
    title = s_is_archive ? "Archive file" : "File actions";
  else if (view == RFID_VIEW_REVIEW) {
    title = s_review_action == PATH_MOVE     ? "Review move"
            : s_review_action == PATH_RENAME ? "Review rename"
                                             : "Review delete";
  } else if (view == RFID_VIEW_FAVORITES) {
    snprintf(search_title,
             sizeof(search_title),
             "Favorites  %u/%u",
             s_favorite_total ? s_favorite_position / RFID_FILE_PATH_PAGE_SIZE + 1U : 0U,
             (s_favorite_total + RFID_FILE_PATH_PAGE_SIZE - 1U) / RFID_FILE_PATH_PAGE_SIZE);
    title = search_title;
  } else if (view == RFID_VIEW_TUNE)
    title = "Tune carrier";
  else if (view == RFID_VIEW_TUNING)
    title = "Tuning carrier";
  else if (view == RFID_VIEW_REPORT) {
    if (s_status.operation == RFID_OPERATION_INFO)
      title = "Record details";
    else if (s_status.operation == RFID_OPERATION_FILE_INFO)
      title = "File information";
    else if (s_status.operation == RFID_OPERATION_RAW_ANALYZE)
      title = "RAW statistics";
    else if (s_status.operation == RFID_OPERATION_RAW_PAIR)
      title = "RAW pair";
    else if (s_status.operation == RFID_OPERATION_LAYOUT)
      title = "Memory plan";
    else if (s_status.operation == RFID_OPERATION_CONFIG)
      title = "EM4305 config";
    else if (s_status.operation == RFID_OPERATION_EM4305_READ)
      title = "EM4305 read";
    else if (s_status.operation == RFID_OPERATION_EM4305_WRITE)
      title = "EM4305 write";
    else if (s_status.operation == RFID_OPERATION_RAW_CAPTURE)
      title = "RAW capture";
    else if (s_status.operation == RFID_OPERATION_RAW_EMULATE)
      title = "RAW replay";
    else if (s_status.operation == RFID_OPERATION_FIELD)
      title = "External field";
    else if (s_status.operation == RFID_OPERATION_TUNE)
      title = "Tuning report";
    else
      title = "Signal report";
  }
  if (view == RFID_VIEW_JOB || view == RFID_VIEW_RESULT) {
    if (!build_activity()) {
      layout_failed();
      return;
    }
    lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
    ui_input_set_screen_handler(input, NULL);
    ui_screen_load_owned(&s_screen, s_screen);
    return;
  }
  s_menu = menu_component_create(s_screen, title, ICON_RFID);
  if (!s_menu.screen) {
    layout_failed();
    return;
  }
  char protocol_label[RFID_PROTOCOL_LABEL_SIZE];
  rfid_protocol_id_t selected_protocol =
      view == RFID_VIEW_READ ? s_read_protocol : s_record.protocol;
  if (rfid_protocol_label(selected_protocol, protocol_label, sizeof(protocol_label)) != ESP_OK) {
    snprintf(protocol_label, sizeof(protocol_label), "%s", "Automatic ASK / PSK");
  }
  switch (view) {
    case RFID_VIEW_PROTOCOLS:
      protocol_rows();
      break;
    case RFID_VIEW_HOME:
      s_is_raw_browser = false;
      clear_search();
      release_result();
      s_read_protocol = RFID_PROTOCOL_AUTO;
      s_record.protocol = s_manual_protocol;
      s_record.length = rfid_protocol_info(s_manual_protocol)->data_size;
      memset(s_folder, 0, sizeof(s_folder));
      memset(s_pending_folder, 0, sizeof(s_pending_folder));
      s_page = 0;
      s_selection[RFID_VIEW_FILES] = 0;
      s_files = (rfid_file_page_t){0};
      s_refresh_files = false;
      s_has_page = false;
      clear_history();
      row("Read", NULL);
      row("Saved on microSD", NULL);
      row("Add manually", NULL);
      row("Extra actions", NULL);
      break;
    case RFID_VIEW_EXTRA:
      s_is_archive = false;
      s_is_raw_browser = false;
      clear_search();
      row("Read ASK only", NULL);
      row("Read PSK only", NULL);
      row("Analyze ASK signal", NULL);
      row("Analyze PSK signal", NULL);
      row("Save ASK report", NULL);
      row("Save PSK report", NULL);
      row("Read EM4305 config", NULL);
      row("Detect external field", NULL);
      row("Tune carrier", NULL);
      row("Analyze RAW file", NULL);
      row("Search library", NULL);
      row("New folder", NULL);
      row("Favorites", NULL);
      row("Browse archive", RFID_FILE_ARCHIVE_DIRECTORY);
      row("Read EM4305 word", NULL);
      row("Write EM4305 word", NULL);
      row("Capture RAW ASK", NULL);
      row("Capture RAW PSK", NULL);
      row("Replay RAW file", NULL);
      break;
    case RFID_VIEW_FAVORITES:
    case RFID_VIEW_PATHS: {
      for (uint8_t i = 0; i < s_paths.count; i++) {
        const rfid_file_path_t *path = &s_paths.entries[i];
        const char *root = s_is_archive ? "Archive root" : "Library root";
        file_row(path->name, path->folder[0] ? path->folder : root, false);
      }
      if (!s_paths.count)
        row(view == RFID_VIEW_FAVORITES ? "No favorites" : "No matching files", NULL);
      if (s_paths.has_more)
        row("Next page", NULL);
      if (view == RFID_VIEW_FAVORITES) {
        if (s_favorite_position >= RFID_FILE_PATH_PAGE_SIZE)
          row("Previous page", NULL);
        row("Refresh favorites", NULL);
      } else {
        if (s_search_page)
          row("Previous page", NULL);
        row("New search",
            s_is_archive && !strcmp(s_query, ARCHIVE_ALL_QUERY) ? "All files" : s_query);
        if (!s_has_layout_error)
          ui_rfid_menu_apply_text_font(s_menu.items[s_menu.item_count - 1], s_query);
      }
      menu_component_set_hint(&s_menu, "OK select   BACK return");
      break;
    }
    case RFID_VIEW_PATH: {
      char path[FILE_DISPLAY_SIZE];
      snprintf(path,
               sizeof(path),
               "%s%s%s",
               s_selected_path.folder,
               *s_selected_path.folder ? "/" : "",
               s_selected_path.name);
      file_row(path, "File information", false);
      if (s_is_archive) {
        if (rfid_text_raw_name_is_valid(s_selected_path.name))
          row("Analyze RAW file", NULL);
        menu_component_set_hint(&s_menu, "OK select   BACK return");
        break;
      }
      row(rfid_text_raw_name_is_valid(s_selected_path.name) ? "Analyze RAW file"
          : s_path_origin == RFID_VIEW_FILES                ? "Open record"
                                                            : "Show in folder",
          NULL);
      row("Move to folder", NULL);
      row(s_path_origin == RFID_VIEW_FAVORITES ? "Remove favorite" : "Add to favorites", NULL);
      row("Rename file", NULL);
      row("Delete file", NULL);
      if (s_path_origin == RFID_VIEW_FAVORITES) {
        if (s_favorite_position)
          row("Move up", NULL);
        if (s_favorite_position + 1U < s_favorite_total)
          row("Move down", NULL);
      }
      if (can_locate_raw())
        row("Show in folder", NULL);
      menu_component_set_hint(&s_menu, "OK select   BACK return");
      break;
    }
    case RFID_VIEW_REVIEW:
      row("Cancel", NULL);
      if (s_review_action == PATH_DELETE)
        row("Cannot be undone", NULL);
      else
        file_row(s_selected_path.name,
                 s_review_action == PATH_MOVE ? "File to move" : "File to rename",
                 false);
      file_row(*s_selected_path.folder ? s_selected_path.folder : "/", "From folder", true);
      if (s_review_action == PATH_MOVE) {
        file_row(*s_review_destination ? s_review_destination : "/", "To folder", true);
        row("Confirm move", NULL);
      } else if (s_review_action == PATH_RENAME) {
        file_row(s_review_destination, "New filename", false);
        row("Confirm rename", NULL);
      } else {
        file_row(s_selected_path.name, "File to delete", false);
        row("Confirm delete", NULL);
      }
      menu_component_set_hint(&s_menu, "OK select   BACK cancel");
      break;
    case RFID_VIEW_TUNE:
    case RFID_VIEW_TUNING:
      if (view == RFID_VIEW_TUNE)
        row("Start field for 15 s", NULL);
      else
        row("Stop tuning", "");
      row("Target Hz", "");
      row("Duty cycle", "");
      row("Tap step", "");
      row("Divider Q8", "");
      row("High ticks", "");
      row("Est. Hz", "");
      row("Est. duty", "");
      if (view == RFID_VIEW_TUNING) {
        row("Set Hz", "");
        row("Set duty", "");
        row("Timer Hz", "");
        row("Timer duty", "");
        row("Data edges", "");
        row("Samples", "");
      }
      if (!s_has_layout_error) {
        s_waiting_for_setting = false;
        menu_component_set_hint(&s_menu,
                                view == RFID_VIEW_TUNE ? "L/R adjust   BACK return"
                                                       : "L/R adjust   BACK stop");
        paint_tuning();
      }
      break;
    case RFID_VIEW_REPORT: {
      char *line = s_status.report;
      bool is_saved = s_has_file && s_status.operation == RFID_OPERATION_INFO;
      if (rfid_service_is_file_report(s_status.operation)) {
        char path[FILE_DISPLAY_SIZE];
        snprintf(path,
                 sizeof(path),
                 "%s%s%s",
                 s_pending_folder,
                 *s_pending_folder ? "/" : "",
                 s_pending_name);
        file_row(path, "Read only", false);
        if (s_is_archive)
          row(RFID_FILE_ARCHIVE_DIRECTORY, NULL);
        if (can_analyze_pair())
          row("Analyze ASK + PSK", NULL);
      }
      if (is_saved) {
        char path[FILE_DISPLAY_SIZE];
        displayed_file(path);
        file_row(path, protocol_label, false);
        // The file row already identifies the protocol. Keep the report within the menu limit.
        char *end = strchr(line, '\n');
        line = end ? end + 1 : line + strlen(line);
      }
      while (*line) {
        char *end = strchr(line, '\n');
        if (end != NULL)
          *end = '\0';
        row(line, NULL);
        if (end == NULL)
          break;
        *end = '\n';
        line = end + 1;
      }
      menu_component_set_hint(&s_menu,
                              is_saved ? "UP/DOWN scroll   OK data   BACK return"
                                       : "UP/DOWN scroll   BACK return");
      break;
    }
    case RFID_VIEW_READ:
      row(protocol_label, NULL);
      row("Start reading", NULL);
      menu_component_set_hint(&s_menu, "L/R protocol   OK choose   BACK return");
      break;
    case RFID_VIEW_FILES:
      if (!s_is_raw_browser)
        s_selection[RFID_VIEW_HOME] = HOME_SAVED_INDEX;
      if (*s_folder)
        file_row(s_folder, "Open parent folder", true);
      if (s_refresh_files || (!s_files.count && !s_page)) {
        const char *title = s_refresh_files    ? "Library changed"
                            : !s_has_page      ? "Library unavailable"
                            : s_is_raw_browser ? "No RAW files"
                                               : "No saved RFID files";
        if (*s_folder) {
          row(title, NULL);
          row("Refresh", NULL);
          row("Return to RFID", NULL);
        } else {
          bind_row(ui_list_empty_create(s_screen, title, RFID_FILE_DIRECTORY, FILE_ICON_RFID));
          menu_component_set_hint(&s_menu, "OK refresh   BACK return");
        }
        break;
      }
      if (!s_files.count) {
        row(s_has_page ? "No files on this page" : "Page unavailable", NULL);
      }
      for (uint8_t i = 0; i < s_files.count; i++) {
        bool is_folder = s_files.is_folder[i];
        file_row(s_files.names[i],
                 is_folder          ? "Folder"
                 : s_is_raw_browser ? "Analyze file"
                                    : "LF RFID record",
                 is_folder);
        if (!is_folder && !s_has_layout_error &&
            !lv_obj_add_event_cb(s_menu.items[s_menu.item_count - 1],
                                 held_file,
                                 LV_EVENT_LONG_PRESSED,
                                 (void *)(uintptr_t)s_menu.item_count)) {
          s_has_layout_error = true;
        }
      }
      if (s_files.has_more)
        row("Next page", NULL);
      if (s_page)
        row("Previous page", NULL);
      row("Refresh", NULL);
      if (s_files.count)
        row("Find in library", NULL);
      if (*s_folder)
        row("Return to RFID", NULL);
      if (s_files.count)
        menu_component_set_hint(&s_menu, "OK open   RIGHT actions   BACK");
      break;
    case RFID_VIEW_MANUAL:
      s_has_file = false;
      s_name[0] = '\0';
      row(protocol_label, NULL);
      row("Data (hex)", s_hex[0] ? s_hex : "Enter complete data");
      row("Review record", NULL);
      row("Memory plan", NULL);
      menu_component_set_hint(&s_menu, "L/R protocol   OK select   BACK return");
      break;
    case RFID_VIEW_RECORD: {
      char brief[RFID_PROTOCOL_BRIEF_SIZE];
      if (rfid_protocol_display_summary(&s_record, brief, sizeof(brief)) != ESP_OK) {
        snprintf(brief, sizeof(brief), "%s", "Description unavailable");
      }
      if (s_has_file) {
        char path[FILE_DISPLAY_SIZE];
        displayed_file(path);
        file_row(path, protocol_label, false);
      } else {
        row(protocol_label, NULL);
      }
      encode_hex();
      row("View complete data", NULL);
      row("Emulate", NULL);
      row("Write to blank tag", NULL);
      row("Save to microSD", NULL);
      char details[sizeof(RECORD_DETAILS_PREFIX) + RFID_PROTOCOL_BRIEF_SIZE];
      snprintf(details, sizeof(details), "%s%s", RECORD_DETAILS_PREFIX, brief);
      row(details, NULL);
      row("Memory plan", NULL);
      row("Edit data", NULL);
      if (s_has_file) {
        row("Rename file", NULL);
        row("Delete saved file", NULL);
      } else if (s_record_origin == RFID_VIEW_READ || s_record_origin == RFID_VIEW_EXTRA) {
        row("Read again", NULL);
      }
      row("Name style", s_name_styles[s_name_style]);
      if (!s_has_layout_error) {
        lv_obj_set_style_max_width(
            s_menu.val_labels[s_menu.item_count - 1], lv_pct(NAME_STYLE_WIDTH_PERCENT), 0);
      }
      break;
    }
    case RFID_VIEW_WRITE:
      row("T5577", NULL);
      row("EM4305", NULL);
      menu_component_set_hint(&s_menu, "OK choose target   BACK record");
      break;
    case RFID_VIEW_RESULT:
    case RFID_VIEW_JOB:
      break;
    default:
      break;
  }
  if (s_has_layout_error) {
    layout_failed();
    return;
  }
  int selected = s_selection[view];
  if (selected >= s_menu.item_count)
    selected = s_menu.item_count - 1;
  if (selected < 0)
    selected = 0;
  menu_component_select(&s_menu, selected);
  lv_obj_add_event_cb(s_screen, deleted, LV_EVENT_DELETE, NULL);
  ui_input_set_screen_handler(input, NULL);
  ui_screen_load_owned(&s_screen, s_screen);
}

static bool library_check_pending(void) {
  if (!s_prepare_ticket)
    return false;
  // The storage check is the only owner of this screen's result slot until admission.
  esp_err_t previous = s_status.cleanup_error;
  esp_err_t error = rfid_service_status(s_prepare_ticket, &s_status);
  if (error == ESP_OK &&
      !rfid_service_status_valid(
          s_prepare_ticket, RFID_OPERATION_PREPARE, RFID_PROTOCOL_AUTO, &s_status)) {
    error = ESP_ERR_INVALID_RESPONSE;
  }
  if (error == ESP_OK && s_status.active) {
    if (s_status.cleanup_error && previous != s_status.cleanup_error) {
      notify(NOTIFY_WARNING, "Waiting for storage release");
    }
    return true;
  }
  (void)rfid_service_detach(s_prepare_ticket);
  s_prepare_ticket = 0;
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "Library check result lost: %s", esp_err_to_name(error));
    led_signal_error();
    notify(NOTIFY_WARNING, "Library check unconfirmed");
  } else if (s_status.stage == RFID_STAGE_FAILED) {
    notify(NOTIFY_WARNING, "Check /sdcard/rfid and microSD");
  } else if (s_status.stage == RFID_STAGE_CANCELLED) {
    notify(NOTIFY_WARNING, "Library check cancelled");
  }
  s_status = (rfid_service_snapshot_t){0};
  return false;
}

static bool submit(rfid_service_request_t *request, rfid_view_t origin) {
  if (!s_is_open || s_is_job_active)
    return false;
  if (library_check_pending()) {
    ESP_LOGW(TAG, "Storage check pending");
    led_signal_warning();
    notify(NOTIFY_WARNING, "Checking microSD. Try again.");
    return false;
  }
  uint32_t ticket;
  request->client = RFID_CLIENT_UI;
  if (request->operation == RFID_OPERATION_SAVE || request->operation == RFID_OPERATION_LOAD ||
      rfid_service_is_file_report(request->operation) ||
      request->operation == RFID_OPERATION_EDIT || request->operation == RFID_OPERATION_RENAME ||
      request->operation == RFID_OPERATION_DELETE) {
    if (origin != RFID_VIEW_PATH)
      strcpy(request->folder, s_folder);
  }
  esp_err_t error = s_timer ? rfid_service_start(request, &ticket) : ESP_ERR_NO_MEM;
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "RFID admission: %s", esp_err_to_name(error));
    led_signal_warning();
    notify(NOTIFY_WARNING, refusal_message(error, request->name[0] || request->folder[0]));
    if (s_from_files && (request->operation == RFID_OPERATION_LOAD ||
                         rfid_service_is_file_report(request->operation))) {
      s_can_inspect_file = false;
      s_job_origin = RFID_VIEW_FILES;
      s_has_completed = true;
      s_status = (rfid_service_snapshot_t){
          .operation = request->operation, .stage = RFID_STAGE_FAILED, .error = error};
      build_view(RFID_VIEW_JOB);
    }
    return false;
  }
  s_is_archive = request->is_archive;
  s_job_protocol_id = request->protocol;
  s_pending_favorite = request->favorite;
  strcpy(s_pending_folder, request->folder);
  if (request->operation == RFID_OPERATION_SEARCH)
    strcpy(s_pending_query, request->query);
  s_is_unchanged_name =
      request->operation == RFID_OPERATION_RENAME && !strcmp(request->name, request->destination);
  const char *name =
      request->operation == RFID_OPERATION_RENAME ? request->destination : request->name;
  snprintf(s_pending_name, sizeof(s_pending_name), "%s", name);
  s_ticket = ticket;
  s_is_write_unknown = false;
  s_can_inspect_file = false;
  s_is_folder_unconfirmed = false;
  s_is_path_change = origin == RFID_VIEW_PATH && s_view == RFID_VIEW_REVIEW;
  s_is_return_pending = false;
  s_open_after_list = false;
  s_requires_file = false;
  s_job_origin = origin;
  s_is_job_active = true;
  s_has_completed = false;
  s_status = (rfid_service_snapshot_t){.ticket = ticket,
                                       .operation = request->operation,
                                       .stage = RFID_STAGE_STARTING,
                                       .active = true};
  if (request->operation == RFID_OPERATION_TUNE) {
    s_is_adjustment_new = false;
    s_selection[RFID_VIEW_TUNING] = TUNE_ACTION;
    build_view(RFID_VIEW_TUNING);
  } else {
    build_view(RFID_VIEW_JOB);
  }
  return true;
}

static void clear_pages(void) {
  if (s_cursors != NULL)
    heap_caps_free(s_cursors);
  s_cursors = NULL;
  s_cursor_capacity = 0;
}

static void clear_history(void) {
  clear_pages();
  while (s_depth) {
    rfid_folder_history_t *parent = &s_parents[--s_depth];
    if (parent->cursors)
      heap_caps_free(parent->cursors);
    *parent = (rfid_folder_history_t){0};
  }
}

static void clear_search(void) {
  while (s_search_cursor) {
    rfid_search_cursor_t *previous = s_search_cursor->previous;
    heap_caps_free(s_search_cursor);
    s_search_cursor = previous;
  }
  memset(&s_paths, 0, sizeof(s_paths));
  memset(&s_selected_path, 0, sizeof(s_selected_path));
  s_review_action = PATH_COUNT;
  memset(s_review_destination, 0, sizeof(s_review_destination));
  memset(s_query, 0, sizeof(s_query));
  memset(s_pending_query, 0, sizeof(s_pending_query));
  s_search_page = 0;
  s_requested_page = 0;
  s_favorite_position = 0;
  s_favorite_total = 0;
}

static void search_submit(const char *text, void *context) {
  if (!s_is_open || (s_view != RFID_VIEW_EXTRA && s_view != RFID_VIEW_PATHS) ||
      (uintptr_t)context != s_generation)
    return;
  if (!rfid_text_search_is_valid(text, "", "")) {
    notify(NOTIFY_WARNING, "Check search text");
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_SEARCH,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .is_archive = s_is_archive};
  strcpy(request.query, text);
  if (submit(&request, s_view))
    s_requested_page = 0;
}

static void open_search(void) {
  const char *initial = s_is_archive && !strcmp(s_query, ARCHIVE_ALL_QUERY) ? "" : s_query;
  keyboard_config_t config = {.title = "Part of a filename",
                              .initial = initial,
                              .min_chars = 1,
                              .max_chars = RFID_FILE_NAME_SIZE - 1U,
                              .mode = KEYBOARD_TEXT};
  keyboard_open_config(&config, search_submit, (void *)(uintptr_t)s_generation);
}

static void select_match(int index) {
  if (index < 0)
    return;
  if (index < s_paths.count) {
    s_selected_path = s_paths.entries[index];
    s_path_origin = RFID_VIEW_PATHS;
    s_selection[RFID_VIEW_PATH] = 0;
    build_view(RFID_VIEW_PATH);
    return;
  }
  int action = index - (s_paths.count ? s_paths.count : 1);
  if (action < 0 || index == s_menu.item_count - 1) {
    open_search();
    return;
  }
  const rfid_file_path_t *after = NULL;
  uint16_t page = s_search_page;
  if (s_paths.has_more && !action) {
    if (++page >= SEARCH_PAGE_LIMIT) {
      notify(NOTIFY_WARNING,
             s_is_archive ? "Archive changed. Search again." : "Library changed. Search again.");
      return;
    }
    after = &s_paths.entries[s_paths.count - 1U];
  } else if (s_search_cursor && page) {
    page--;
    if (s_search_cursor->previous)
      after = &s_search_cursor->previous->path;
  } else {
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_SEARCH,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .is_archive = s_is_archive};
  strcpy(request.query, s_query);
  if (after) {
    strcpy(request.folder, after->folder);
    strcpy(request.name, after->name);
  }
  if (submit(&request, RFID_VIEW_PATHS))
    s_requested_page = page;
}

static void folder_submit(const char *text, void *context) {
  if (!s_is_open || !text || !*text || (uintptr_t)context != s_generation)
    return;
  if (s_view == RFID_VIEW_EXTRA) {
    if (!rfid_text_folder_is_writable(text)) {
      ESP_LOGW(TAG, "Invalid new folder");
      led_signal_warning();
      notify(NOTIFY_WARNING, "Check folder path");
      return;
    }
    rfid_service_request_t request = {.operation = RFID_OPERATION_CREATE_FOLDER,
                                      .protocol = RFID_PROTOCOL_AUTO};
    strcpy(request.folder, text);
    (void)submit(&request, RFID_VIEW_EXTRA);
    return;
  }
  if (s_view != RFID_VIEW_PATH)
    return;
  const char *destination = !strcmp(text, "/") ? "" : text;
  if (!rfid_text_move_is_valid(s_selected_path.folder, s_selected_path.name, destination)) {
    ESP_LOGW(TAG, "Invalid move destination");
    led_signal_warning();
    notify(NOTIFY_WARNING, "Choose another folder");
    return;
  }
  review_change(PATH_MOVE, destination);
}

static void path_rename_submit(const char *text, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_PATH || (uintptr_t)context != s_generation)
    return;
  const char *folder = s_selected_path.folder;
  const char *name = s_selected_path.name;
  bool is_valid =
      rfid_text_raw_name_is_valid(name)
          ? rfid_text_raw_rename_is_valid(folder, name, text)
          : rfid_text_folder_is_writable(folder) && rfid_text_name_is_valid(name, false) &&
                rfid_text_name_is_valid(text, false) && !rfid_text_names_equal(name, text);
  if (!is_valid) {
    ESP_LOGW(TAG, "Invalid archive filename");
    led_signal_warning();
    notify(NOTIFY_WARNING, "Choose another filename");
    return;
  }
  review_change(PATH_RENAME, text);
}

static void review_change(rfid_path_action_t action, const char *destination) {
  s_review_action = action;
  strcpy(s_review_destination, destination);
  s_selection[RFID_VIEW_REVIEW] = REVIEW_CANCEL;
  build_view(RFID_VIEW_REVIEW);
}

static void review_action(int index) {
  if (index == REVIEW_CANCEL) {
    s_review_action = PATH_COUNT;
    memset(s_review_destination, 0, sizeof(s_review_destination));
    build_view(RFID_VIEW_PATH);
  } else if (index == REVIEW_CONFIRM) {
    bool is_raw = rfid_text_raw_name_is_valid(s_selected_path.name);
    rfid_service_request_t request = {.protocol = RFID_PROTOCOL_AUTO};
    if (s_review_action == PATH_MOVE)
      request.operation = RFID_OPERATION_MOVE;
    else if (s_review_action == PATH_RENAME)
      request.operation = is_raw ? RFID_OPERATION_RAW_RENAME : RFID_OPERATION_RENAME;
    else if (s_review_action == PATH_DELETE)
      request.operation = is_raw ? RFID_OPERATION_RAW_DELETE : RFID_OPERATION_DELETE;
    else
      return;
    strcpy(request.folder, s_selected_path.folder);
    strcpy(request.name, s_selected_path.name);
    strcpy(request.destination, s_review_destination);
    (void)submit(&request, RFID_VIEW_PATH);
  }
}

static void favorite_action(rfid_favorite_action_t action, uint8_t page) {
  rfid_service_request_t request = {.operation = RFID_OPERATION_FAVORITES,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .favorite = {action, page}};
  if (action != RFID_FAVORITE_LIST) {
    strcpy(request.folder, s_selected_path.folder);
    strcpy(request.name, s_selected_path.name);
  }
  (void)submit(&request, s_view);
}

static void accept_favorites(const rfid_file_favorites_t *favorites) {
  clear_search();
  clear_history();
  s_is_raw_browser = false;
  s_refresh_files = false;
  s_has_page = false;
  s_has_file = false;
  s_folder[0] = 0;
  s_page = 0;
  s_files = (rfid_file_page_t){0};
  s_selection[RFID_VIEW_FILES] = 0;
  s_selection[RFID_VIEW_EXTRA] = EXTRA_FAVORITES;
  s_paths = favorites->paths;
  s_favorite_position = favorites->position;
  s_favorite_total = favorites->total;
  s_selection[RFID_VIEW_FAVORITES] = favorites->position % RFID_FILE_PATH_PAGE_SIZE;
  build_view(RFID_VIEW_FAVORITES);
}

static void select_favorite(int index) {
  if (index < 0 || index >= s_menu.item_count)
    return;
  uint8_t page = s_favorite_position / RFID_FILE_PATH_PAGE_SIZE;
  if (index < s_paths.count) {
    s_favorite_position = page * RFID_FILE_PATH_PAGE_SIZE + index;
    s_selected_path = s_paths.entries[index];
    s_path_origin = RFID_VIEW_FAVORITES;
    s_selection[RFID_VIEW_PATH] = 0;
    build_view(RFID_VIEW_PATH);
    return;
  }
  if (!s_paths.count || index == s_menu.item_count - 1)
    page = 0;
  else if (s_paths.has_more && index == s_paths.count)
    page++;
  else if (page)
    page--;
  favorite_action(RFID_FAVORITE_LIST, page);
}

static bool can_locate_raw(void) {
  return s_path_origin != RFID_VIEW_FILES && rfid_text_raw_name_is_valid(s_selected_path.name);
}

static void path_action(int index) {
  if (s_is_archive && index != PATH_INFO &&
      !(index == PATH_OPEN && rfid_text_raw_name_is_valid(s_selected_path.name)))
    return;
  bool is_raw_location = index >= PATH_COUNT && index == s_menu.item_count - 1 && can_locate_raw();
  if (index == PATH_FAVORITE) {
    favorite_action(s_path_origin == RFID_VIEW_FAVORITES ? RFID_FAVORITE_UNPIN : RFID_FAVORITE_PIN,
                    0);
    return;
  }
  if (!is_raw_location && index >= PATH_COUNT && index < s_menu.item_count &&
      s_path_origin == RFID_VIEW_FAVORITES) {
    favorite_action(
        index == PATH_COUNT && s_favorite_position ? RFID_FAVORITE_UP : RFID_FAVORITE_DOWN, 0);
    return;
  }
  if (index == PATH_MOVE) {
    keyboard_config_t config = {.title = "Folder (/ for root)",
                                .min_chars = 1,
                                .max_chars = RFID_FILE_NAME_SIZE - 1U,
                                .mode = KEYBOARD_TEXT};
    keyboard_open_config(&config, folder_submit, (void *)(uintptr_t)s_generation);
    return;
  }
  if (index == PATH_RENAME) {
    keyboard_config_t config = {.title = "New filename",
                                .initial = s_selected_path.name,
                                .min_chars = 1,
                                .max_chars = RFID_FILE_NAME_SIZE - 1U,
                                .mode = KEYBOARD_TEXT};
    keyboard_open_config(&config, path_rename_submit, (void *)(uintptr_t)s_generation);
    return;
  }
  if (index == PATH_DELETE) {
    review_change(PATH_DELETE, "");
    return;
  }
  if (index != PATH_INFO && index != PATH_OPEN && !is_raw_location)
    return;
  rfid_service_request_t request = {.operation = RFID_OPERATION_FILE_INFO,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .is_archive = s_is_archive};
  strcpy(request.name, s_selected_path.name);
  strcpy(request.folder, s_selected_path.folder);
  if (is_raw_location) {
    request.operation = RFID_OPERATION_RAW_LOCATE;
    request.include_folders = true;
  } else if (index == PATH_OPEN) {
    if (rfid_text_raw_name_is_valid(request.name))
      request.operation = RFID_OPERATION_RAW_ANALYZE;
    else if (s_path_origin == RFID_VIEW_FILES)
      request.operation = RFID_OPERATION_LOAD;
    else {
      request.operation = RFID_OPERATION_LOCATE;
      request.include_folders = true;
    }
  }
  if (submit(&request, RFID_VIEW_PATH) && rfid_service_is_location(request.operation)) {
    s_requires_file = true;
    s_open_after_list = true;
  }
}

static esp_err_t accept_search(const rfid_file_paths_t *paths) {
  if (s_requested_page > s_search_page) {
    rfid_search_cursor_t *cursor =
        heap_caps_malloc(sizeof(*cursor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cursor) {
      ESP_LOGE(TAG, "Cannot retain search cursor");
      return ESP_ERR_NO_MEM;
    }
    cursor->previous = s_search_cursor;
    strcpy(cursor->path.folder, s_pending_folder);
    strcpy(cursor->path.name, s_pending_name);
    s_search_cursor = cursor;
  } else {
    while (s_search_page > s_requested_page && s_search_cursor) {
      rfid_search_cursor_t *previous = s_search_cursor->previous;
      heap_caps_free(s_search_cursor);
      s_search_cursor = previous;
      s_search_page--;
    }
  }
  s_search_page = s_requested_page;
  s_paths = *paths;
  strcpy(s_query, s_pending_query);
  s_selection[RFID_VIEW_PATHS] = 0;
  return ESP_OK;
}

static void accept_page(const rfid_file_page_t *files) {
  size_t next = strlen(s_pending_folder);
  size_t current = strlen(s_folder);
  if (s_page != s_pending_page || next != current)
    s_selection[RFID_VIEW_FILES] = 0;
  // Transfer cursor ownership only after the requested directory has actually opened.
  if (next > current) {
    if (!s_page)
      clear_pages();
    s_parents[s_depth++] = (rfid_folder_history_t){
        .cursors = s_cursors, .capacity = s_cursor_capacity, .page = s_page};
    s_cursors = NULL;
    s_cursor_capacity = 0;
  } else if (next < current) {
    clear_pages();
    if (s_depth) {
      rfid_folder_history_t *parent = &s_parents[--s_depth];
      s_cursors = parent->cursors;
      s_cursor_capacity = parent->capacity;
      *parent = (rfid_folder_history_t){0};
    }
    const char *child = s_folder + next + (next != 0);
    for (uint8_t i = 0; i < files->count; i++) {
      if (files->is_folder[i] && !strcmp(files->names[i], child)) {
        s_selection[RFID_VIEW_FILES] = i + (next != 0);
        break;
      }
    }
  }
  strcpy(s_folder, s_pending_folder);
  s_page = s_pending_page;
  if (!s_page)
    clear_pages();
  s_files = *files;
  s_has_page = true;
  s_refresh_files = false;
}

static bool list_folder(const char *folder, uint16_t page) {
  rfid_service_request_t request = {
      .operation = RFID_OPERATION_LIST, .include_folders = true, .protocol = RFID_PROTOCOL_AUTO};
  if (s_is_raw_browser)
    request.operation = RFID_OPERATION_RAW_LIST;
  size_t next = strlen(folder);
  size_t current = strlen(s_folder);
  if (next >= sizeof(request.folder) || (next > current && s_depth >= FOLDER_DEPTH_LIMIT)) {
    notify(NOTIFY_WARNING, "Folder path too long");
    return false;
  }
  strcpy(request.folder, folder);
  if (next < current && s_depth) {
    const rfid_folder_history_t *parent = &s_parents[s_depth - 1U];
    page = parent->page;
    if (page)
      strcpy(request.name, parent->cursors[page]);
  } else if (page) {
    if (page >= s_cursor_capacity)
      return false;
    snprintf(request.name, sizeof(request.name), "%s", s_cursors[page]);
  }
  if (!submit(&request, RFID_VIEW_FILES))
    return false;
  s_pending_page = page;
  strcpy(s_pending_folder, folder);
  return true;
}

static bool locate_entry(const char *name, bool requires_file) {
  if (!name || !name[0] || strnlen(name, RFID_FILE_NAME_SIZE) >= RFID_FILE_NAME_SIZE) {
    notify(NOTIFY_WARNING, "Check the entry name");
    return false;
  }
  rfid_service_request_t request = {
      .operation = RFID_OPERATION_LOCATE, .include_folders = true, .protocol = RFID_PROTOCOL_AUTO};
  if (s_is_raw_browser)
    request.operation = RFID_OPERATION_RAW_LOCATE;
  strcpy(request.folder, s_folder);
  strcpy(request.name, name);
  if (!submit(&request, RFID_VIEW_FILES) || !s_is_open || !s_is_job_active)
    return false;
  s_requires_file = requires_file;
  strcpy(s_pending_folder, request.folder);
  return true;
}

static void find_submit(const char *name, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_FILES || (uintptr_t)context != s_generation)
    return;
  if (locate_entry(name, false))
    s_open_after_list = true;
}

static bool list_files(uint16_t page) {
  // A jump stores the preceding page's last entry, without scanning all earlier pages.
  if (page && page + 1U == s_page && s_page < s_cursor_capacity && !s_cursors[page][0]) {
    return locate_entry(s_cursors[s_page], false);
  }
  return list_folder(s_folder, page);
}

static void parent_folder(void) {
  char path[RFID_FILE_NAME_SIZE];
  strcpy(path, s_folder);
  char *slash = strrchr(path, '/');
  if (slash)
    *slash = 0;
  else
    path[0] = 0;
  if (!list_folder(path, 0))
    build_view(RFID_VIEW_HOME);
}

static bool reserve_cursor(uint16_t page) {
  if (page >= CURSOR_LIMIT)
    return false;
  if (!page || page < s_cursor_capacity)
    return true;
  size_t count = s_cursor_capacity ? s_cursor_capacity : CURSOR_INITIAL_CAPACITY;
  while (count <= page) {
    count *= CURSOR_GROWTH;
    if (count > CURSOR_LIMIT)
      count = CURSOR_LIMIT;
  }
  void *history =
      heap_caps_realloc(s_cursors, count * sizeof(*s_cursors), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (history == NULL) {
    ESP_LOGE(TAG, "Cannot extend RFID page history");
    led_signal_error();
    return false;
  }
  s_cursors = history;
  memset(s_cursors + s_cursor_capacity, 0, (count - s_cursor_capacity) * sizeof(*s_cursors));
  s_cursor_capacity = (uint16_t)count;
  return true;
}

static esp_err_t prepare_location(const rfid_file_page_t *files) {
  uint16_t page = files->position / RFID_FILE_PAGE_SIZE;
  if (s_requires_file && files->is_folder[files->position % RFID_FILE_PAGE_SIZE]) {
    return ESP_ERR_NOT_FOUND;
  }
  if (!reserve_cursor(page))
    return ESP_ERR_NO_MEM;
  if (page) {
    memset(s_cursors, 0, s_cursor_capacity * sizeof(*s_cursors));
    strcpy(s_cursors[page], files->cursor);
  }
  s_pending_page = page;
  return ESP_OK;
}

static void next_page(void) {
  uint16_t page = s_page + 1U;
  if (page >= CURSOR_LIMIT) {
    ESP_LOGW(TAG, "RFID directory changed during paging");
    led_signal_warning();
    notify(NOTIFY_WARNING, "Refresh the library");
    return;
  }
  if (!reserve_cursor(page)) {
    notify(NOTIFY_WARNING, "Not enough memory for next page");
    return;
  }
  snprintf(s_cursors[page], RFID_FILE_NAME_SIZE, "%s", s_files.names[s_files.count - 1U]);
  list_files(page);
}

static void return_after_success(void) {
  s_is_return_pending = false;
  if (s_status.operation == RFID_OPERATION_WRITE && !s_has_file) {
    build_view(RFID_VIEW_RECORD);
    return;
  }
  uint16_t page = s_refresh_files ? 0 : s_page;
  if (page && !s_files.count && !s_files.has_more)
    page--;
  if (s_from_files || !(s_has_file ? locate_entry(s_name, true) : list_files(page))) {
    build_view(RFID_VIEW_FILES);
    return;
  }
  s_open_after_list = s_is_open && s_is_job_active;
}

static void inspect_failed_file(void) {
  if (!s_can_inspect_file || s_view != RFID_VIEW_JOB || s_is_job_active)
    return;
  rfid_service_request_t request = {.operation = RFID_OPERATION_FILE_INFO,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .is_archive = s_is_archive};
  if (s_status.operation == RFID_OPERATION_RAW_PAIR) {
    if (rfid_text_raw_part_name(s_pending_name, s_status.raw.part, request.name) != ESP_OK)
      return;
  } else {
    strcpy(request.name, s_pending_name);
  }
  strcpy(request.folder, s_pending_folder);
  (void)submit(&request, s_job_origin);
}

static void finish_job(void) {
  if (s_is_job_active) {
    (void)rfid_service_stop(s_ticket);
    return;
  }
  if (is_read_result()) {
    build_view(RFID_VIEW_RECORD);
    return;
  }
  if (has_name_conflict()) {
    if (s_status.operation == RFID_OPERATION_SIGNAL) {
      char stem[RFID_FILE_NAME_SIZE];
      strcpy(stem, s_pending_name);
      stem[strlen(stem) - (sizeof(REPORT_EXTENSION) - 1U)] = 0;
      s_signal_mode = s_job_protocol_id;
      build_view(RFID_VIEW_EXTRA);
      if (s_is_open)
        open_report_editor(stem);
      return;
    }
    bool is_rename = s_status.operation == RFID_OPERATION_RENAME;
    build_view(RFID_VIEW_RECORD);
    if (s_is_open)
      open_name_editor(is_rename, s_pending_name);
    return;
  }
  if (s_status.stage == RFID_STAGE_DONE) {
    if (rfid_service_has_report(s_status.operation)) {
      s_selection[RFID_VIEW_REPORT] = 0;
      build_view(RFID_VIEW_REPORT);
      return;
    }
    if (s_is_return_pending && (s_status.operation == RFID_OPERATION_DELETE || s_is_path_change)) {
      return_after_success();
      return;
    }
  }
  s_is_return_pending = false;
  build_view(s_job_origin);
}

static void tick(lv_timer_t *timer) {
  if (!s_is_open || !s_timer || timer != s_timer)
    return;
  if (s_prepare_ticket) {
    (void)library_check_pending();
    return;
  }
  if (s_view != RFID_VIEW_JOB && s_view != RFID_VIEW_TUNING)
    return;
  if (s_has_completed) {
    if (s_is_return_pending && lv_tick_elaps(s_success_at) >= SUCCESS_RETURN_MS &&
        !keyboard_is_open() && !msgbox_is_open() && !ui_input_is_locked()) {
      return_after_success();
    }
    return;
  }
  uint16_t windows = s_view == RFID_VIEW_TUNING ? s_status.field.windows : 0;
  rfid_service_snapshot_t status;
  esp_err_t error = rfid_service_status(s_ticket, &status);
  const rfid_service_selection_t selection = {.reader = s_job_protocol_id,
                                              .folder = s_pending_folder,
                                              .after = s_pending_name,
                                              .query = s_pending_query,
                                              .favorite = s_pending_favorite,
                                              .is_archive = s_is_archive};
  if (error == ESP_OK &&
      (!rfid_service_status_matches(s_ticket, s_status.operation, &selection, &status) ||
       (status.operation == RFID_OPERATION_WRITE && status.stage == RFID_STAGE_DONE &&
        (status.record.protocol != s_record.protocol || status.record.length != s_record.length ||
         memcmp(status.record.data, s_record.data, status.record.length) != 0)))) {
    error = ESP_ERR_INVALID_RESPONSE;
    if (status.active && status.ticket == s_ticket)
      (void)rfid_service_detach(s_ticket);
    ESP_LOGE(TAG, "Invalid status for ticket %lu", (unsigned long)s_ticket);
    led_signal_error();
  }
  if (error == ESP_OK && status.operation == RFID_OPERATION_SEARCH &&
      status.stage == RFID_STAGE_DONE) {
    error = accept_search(&status.paths);
    if (error == ESP_ERR_NO_MEM)
      led_signal_error();
  }
  if (error == ESP_OK && rfid_service_is_location(status.operation) &&
      status.stage == RFID_STAGE_DONE) {
    error = prepare_location(&status.files);
    if (error == ESP_ERR_NOT_FOUND) {
      ESP_LOGW(TAG, "Saved entry is now a folder");
      led_signal_warning();
    }
  }
  if (error != ESP_OK || status.stage != s_status.stage)
    s_event_number = 0;
  if (error != ESP_OK) {
    /* A missing ticket cannot grant permission to stop another consumer. */
    s_is_write_unknown = s_status.operation == RFID_OPERATION_WRITE;
    s_is_folder_unconfirmed = s_is_path_change || rfid_service_is_organization(s_status.operation);
    if (s_status.operation == RFID_OPERATION_FAVORITES &&
        s_pending_favorite.action != RFID_FAVORITE_LIST) {
      s_is_folder_unconfirmed = true;
      s_job_origin = RFID_VIEW_EXTRA;
      clear_search();
    }
    s_status = (rfid_service_snapshot_t){.ticket = s_ticket,
                                         .operation = s_status.operation,
                                         .write_submitted = s_status.write_submitted,
                                         .error = error,
                                         .stage = RFID_STAGE_FAILED};
    s_is_job_active = false;
    s_has_completed = true;
  } else {
    s_status = status;
    s_is_adjustment_new = false;
    s_is_job_active = status.active;
    s_has_completed = !status.active;
    s_can_inspect_file = rfid_service_can_inspect_file(&status);
    if (!s_is_path_change && s_has_completed && status.stage == RFID_STAGE_DONE && !status.error &&
        !status.cleanup_error) {
      if (status.operation == RFID_OPERATION_SAVE || status.operation == RFID_OPERATION_EDIT ||
          status.operation == RFID_OPERATION_RENAME || status.operation == RFID_OPERATION_DELETE ||
          (status.operation == RFID_OPERATION_WRITE && status.write_submitted &&
           status.has_record)) {
        s_success_at = lv_tick_get();
        s_is_return_pending = true;
      }
      if (status.operation == RFID_OPERATION_SEARCH) {
        build_view(RFID_VIEW_PATHS);
        return;
      }
      if (status.operation == RFID_OPERATION_FAVORITES) {
        accept_favorites(&status.favorites);
        return;
      }
      if (rfid_service_is_listing(status.operation)) {
        if (s_job_origin == RFID_VIEW_PATH) {
          clear_search();
          s_is_raw_browser = status.operation == RFID_OPERATION_RAW_LOCATE;
          strcpy(s_folder, s_pending_folder);
        }
        accept_page(&status.files);
        if (rfid_service_is_location(status.operation)) {
          s_selection[RFID_VIEW_FILES] = status.files.position % RFID_FILE_PAGE_SIZE + !!*s_folder;
        }
        if (s_open_after_list) {
          s_open_after_list = false;
          build_view(RFID_VIEW_FILES);
          return;
        }
      }
      if (status.has_record &&
          (status.operation == RFID_OPERATION_READ || status.operation == RFID_OPERATION_LOAD)) {
        s_record = status.record;
        s_selection[RFID_VIEW_RECORD] = 0;
        s_is_edited = false;
        s_has_file = status.operation == RFID_OPERATION_LOAD;
        s_record_origin = s_has_file ? RFID_VIEW_FILES : s_job_origin;
        if (status.operation == RFID_OPERATION_READ) {
          // Detail jobs can replace the ticket while the user reviews a local result.
          s_record_reader = s_job_protocol_id;
          s_read_summary = status.read_activity;
          s_view = RFID_VIEW_RESULT;
        }
      }
      if (status.operation == RFID_OPERATION_EDIT)
        s_record = s_pending_record;
      if ((status.operation == RFID_OPERATION_RENAME && !s_is_unchanged_name) ||
          status.operation == RFID_OPERATION_SAVE) {
        s_refresh_files = true;
        s_selection[RFID_VIEW_FILES] = 0;
      }
      if (status.operation == RFID_OPERATION_SAVE || status.operation == RFID_OPERATION_LOAD ||
          status.operation == RFID_OPERATION_RENAME) {
        snprintf(s_name, sizeof(s_name), "%s", s_pending_name);
        s_has_file = true;
      }
      if (status.operation == RFID_OPERATION_LOAD && status.has_record) {
        build_view(RFID_VIEW_RECORD);
        return;
      }
      if (status.operation == RFID_OPERATION_DELETE) {
        s_has_file = false;
        s_name[0] = '\0';
        for (uint8_t i = 0; i < s_files.count; i++) {
          if (strcmp(s_files.names[i], s_pending_name) != 0)
            continue;
          s_files.count--;
          if (i < s_files.count) {
            memmove(&s_files.is_folder[i],
                    &s_files.is_folder[i + 1U],
                    (s_files.count - i) * sizeof(s_files.is_folder[0]));
            memmove(
                s_files.names[i], s_files.names[i + 1U], (s_files.count - i) * RFID_FILE_NAME_SIZE);
          }
          s_selection[RFID_VIEW_FILES] = 0;
          break;
        }
      }
    }
  }
  if (s_has_completed)
    s_open_after_list = false;
  if (s_is_path_change && (s_status.stage == RFID_STAGE_DONE || s_is_folder_unconfirmed)) {
    s_job_origin = s_path_origin == RFID_VIEW_FILES ? RFID_VIEW_FILES : RFID_VIEW_EXTRA;
    s_has_file = false;
    s_name[0] = 0;
    s_refresh_files = true;
    s_has_page = false;
    s_page = 0;
    s_files = (rfid_file_page_t){0};
    clear_pages();
    s_selection[RFID_VIEW_FILES] = 0;
    clear_search();
    if (!s_is_folder_unconfirmed && s_job_origin == RFID_VIEW_FILES) {
      s_success_at = lv_tick_get();
      s_is_return_pending = true;
    }
  }
  if (rfid_service_is_location(s_status.operation) && s_requires_file &&
      s_status.stage == RFID_STAGE_FAILED && s_status.error == ESP_ERR_NOT_FOUND) {
    s_refresh_files = true;
    s_selection[RFID_VIEW_FILES] = 0;
  }
  if ((s_status.operation == RFID_OPERATION_LIST ||
       s_status.operation == RFID_OPERATION_RAW_LIST) &&
      s_status.stage == RFID_STAGE_FAILED && !s_files.count &&
      !strcmp(s_folder, s_pending_folder)) {
    s_has_page = false;
  }
  if (s_view == RFID_VIEW_TUNING) {
    if (!s_is_job_active || s_status.stage == RFID_STAGE_STOPPING)
      build_view(RFID_VIEW_JOB);
    else if (s_status.field.windows != windows)
      paint_tuning();
    return;
  }
  paint_job();
}

static void hex_submit(const char *text, void *context) {
  if (!s_is_open || (s_view != RFID_VIEW_MANUAL && s_view != RFID_VIEW_RECORD) ||
      (uintptr_t)context != s_generation)
    return;
  const size_t length = s_record.length * HEX_PER_BYTE;
  if (strlen(text) != length) {
    notify(NOTIFY_WARNING, "Enter the complete hex data");
    return;
  }
  uint8_t bytes[RFID_PROTOCOL_DATA_MAX] = {0};
  for (size_t i = 0; i < length; i++) {
    const char *digit = strchr("0123456789ABCDEF", text[i]);
    if (!digit)
      digit = strchr("0123456789abcdef", text[i]);
    if (!digit) {
      notify(NOTIFY_WARNING, "Invalid hexadecimal data");
      return;
    }
    unsigned value =
        text[i] <= '9' ? (unsigned)(text[i] - '0') : (unsigned)((text[i] | 0x20) - 'a' + 10);
    bytes[i / HEX_PER_BYTE] = (bytes[i / HEX_PER_BYTE] << HEX_NIBBLE_BITS) | value;
  }
  if (s_view == RFID_VIEW_RECORD && s_has_file) {
    s_pending_record = s_record;
    memcpy(s_pending_record.data, bytes, sizeof(bytes));
    confirm_file_change(false);
    return;
  }
  if (s_view == RFID_VIEW_RECORD && memcmp(s_record.data, bytes, s_record.length)) {
    s_is_edited = true;
  }
  memcpy(s_record.data, bytes, sizeof(bytes));
  snprintf(s_hex, sizeof(s_hex), "%s", text);
  build_view(s_view);
}

static void save_submit(const char *name, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_RECORD || (uintptr_t)context != s_generation)
    return;
  if (!name[0] || strlen(name) + sizeof(FILE_EXTENSION) > sizeof(s_name)) {
    notify(NOTIFY_WARNING, "Invalid filename");
    return;
  }
  rfid_service_request_t request = {
      .operation = RFID_OPERATION_SAVE, .protocol = s_record.protocol, .record = s_record};
  snprintf(request.name, sizeof(request.name), "%s" FILE_EXTENSION, name);
  (void)submit(&request, RFID_VIEW_RECORD);
}

static void retry_prompt(void) {
  msgbox_open_ex(LV_SYMBOL_WARNING,
                 "Discard the unsaved reading and start again?",
                 "Read again",
                 "Keep",
                 retry_confirm,
                 false);
}

static void retry_confirm(bool confirmed) {
  if (!confirmed || !s_is_open || (s_view != RFID_VIEW_RECORD && !is_read_result()) || s_has_file)
    return;
  rfid_service_request_t request = {
      .operation = RFID_OPERATION_READ, .protocol = s_record_reader, .timeout_ms = READ_TIMEOUT_MS};
  if (submit(&request, s_record_origin))
    clear_record();
}

static void clear_record(void) {
  s_read_summary = (rfid_service_read_activity_t){0};
  s_is_edited = false;
  memset(s_record.data, 0, sizeof(s_record.data));
  memset(s_hex, 0, sizeof(s_hex));
  s_pending_record = (rfid_protocol_record_t){0};
}

static void release_result(void) {
  if (s_ticket)
    (void)rfid_service_detach(s_ticket);
  s_ticket = 0;
  s_status = (rfid_service_snapshot_t){0};
  s_is_job_active = false;
  s_is_path_change = false;
  s_can_inspect_file = false;
  s_has_completed = false;
  s_is_return_pending = false;
  s_open_after_list = false;
  s_has_file = false;
  memset(s_name, 0, sizeof(s_name));
  memset(s_pending_name, 0, sizeof(s_pending_name));
  clear_record();
}

static void discard_confirm(bool confirmed) {
  if (confirmed && is_read_result())
    build_view(RFID_VIEW_HOME);
}

static void discard_prompt(void) {
  msgbox_open_ex(LV_SYMBOL_WARNING,
                 "Exit to RFID menu and discard the unsaved reading?",
                 "Discard",
                 "Keep",
                 discard_confirm,
                 false);
}

static void edit_confirm(bool confirmed) {
  if (!confirmed || !s_is_open || s_view != RFID_VIEW_RECORD || !s_has_file)
    return;
  rfid_service_request_t request = {.operation = RFID_OPERATION_EDIT,
                                    .protocol = s_pending_record.protocol,
                                    .record = s_pending_record};
  snprintf(request.name, sizeof(request.name), "%s", s_name);
  (void)submit(&request, RFID_VIEW_RECORD);
}

static void rename_submit(const char *name, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_RECORD || !s_has_file || (uintptr_t)context != s_generation)
    return;
  if (!name[0] || strlen(name) + sizeof(FILE_EXTENSION) > sizeof(s_name)) {
    notify(NOTIFY_WARNING, "Invalid filename");
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_RENAME,
                                    .protocol = RFID_PROTOCOL_AUTO};
  snprintf(request.name, sizeof(request.name), "%s", s_name);
  if (strlen(s_name) == strlen(name) + sizeof(FILE_EXTENSION) - 1U &&
      !strncmp(name, s_name, strlen(name))) {
    strcpy(request.destination, s_name);
  } else {
    snprintf(request.destination, sizeof(request.destination), "%s" FILE_EXTENSION, name);
  }
  (void)submit(&request, RFID_VIEW_RECORD);
}

static void open_name_editor(bool is_rename, const char *name) {
  char stem[RFID_FILE_NAME_SIZE];
  snprintf(stem, sizeof(stem), "%s", name);
  size_t length = strlen(stem);
  if (length >= sizeof(FILE_EXTENSION))
    stem[length - sizeof(FILE_EXTENSION) + 1U] = '\0';
  keyboard_config_t config = {.title = is_rename ? "Rename (.rfid)" : "Save name (.rfid)",
                              .initial = stem,
                              .min_chars = 1,
                              .max_chars = sizeof(stem) - sizeof(FILE_EXTENSION),
                              .mode = KEYBOARD_FILENAME};
  keyboard_open_config(
      &config, is_rename ? rename_submit : save_submit, (void *)(uintptr_t)s_generation);
  ui_rfid_menu_apply_text_font(s_screen, stem);
}

static void signal_submit(const char *name, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_EXTRA || (uintptr_t)context != s_generation)
    return;
  rfid_service_request_t request = {.operation = RFID_OPERATION_SIGNAL,
                                    .protocol = s_signal_mode,
                                    .timeout_ms = RFID_SIGNAL_DEFAULT_MS};
  if (name != NULL) {
    if (!name[0] || strlen(name) + sizeof(REPORT_EXTENSION) > sizeof(request.name)) {
      notify(NOTIFY_WARNING, "Invalid report name");
      return;
    }
    snprintf(request.name, sizeof(request.name), "%s" REPORT_EXTENSION, name);
  }
  (void)submit(&request, RFID_VIEW_EXTRA);
}

static void open_report_editor(const char *stem) {
  keyboard_config_t config = {.title = "Report name (.txt)",
                              .initial = stem,
                              .max_chars = RFID_FILE_NAME_SIZE - sizeof(REPORT_EXTENSION),
                              .min_chars = 1,
                              .mode = KEYBOARD_FILENAME};
  keyboard_open_config(&config, signal_submit, (void *)(uintptr_t)s_generation);
  ui_rfid_menu_apply_text_font(s_screen, stem);
}

static bool parse_hex32(const char *text, uint32_t *out_value) {
  if (!text || !out_value || !*text || strlen(text) > sizeof(uint32_t) * 2U)
    return false;
  uint32_t value = 0;
  for (const char *cursor = text; *cursor; cursor++) {
    unsigned digit;
    if (*cursor >= '0' && *cursor <= '9')
      digit = (unsigned)(*cursor - '0');
    else if (*cursor >= 'A' && *cursor <= 'F')
      digit = (unsigned)(*cursor - 'A') + 10U;
    else if (*cursor >= 'a' && *cursor <= 'f')
      digit = (unsigned)(*cursor - 'a') + 10U;
    else
      return false;
    value = (value << HEX_NIBBLE_BITS) | digit;
  }
  *out_value = value;
  return true;
}

static bool parse_em4305_text(const char *text,
                              bool is_write,
                              uint8_t *out_address,
                              uint32_t *out_password,
                              uint32_t *out_data) {
  if (!text || !out_address || !out_password || (is_write && !out_data))
    return false;
  char copy[64];
  if (strlen(text) >= sizeof(copy))
    return false;
  strcpy(copy, text);
  char *tokens[4] = {0};
  char *save = NULL;
  size_t count = 0;
  for (char *token = strtok_r(copy, " \t", &save); token && count < 4;
       token = strtok_r(NULL, " \t", &save)) {
    tokens[count++] = token;
  }
  if (strtok_r(NULL, " \t", &save) != NULL || count != (is_write ? 3U : 2U))
    return false;
  char *end = NULL;
  unsigned long address = strtoul(tokens[0], &end, DECIMAL_BASE);
  if (end == tokens[0] || *end || address >= RFID_CONFIG_MEMORY_WORDS)
    return false;
  if (!parse_hex32(tokens[is_write ? 2U : 1U], out_password))
    return false;
  if (is_write && !parse_hex32(tokens[1], out_data))
    return false;
  *out_address = (uint8_t)address;
  return true;
}

static void em4305_read_submit(const char *text, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_EXTRA || (uintptr_t)context != s_generation)
    return;
  uint8_t address;
  uint32_t password;
  if (!parse_em4305_text(text, false, &address, &password, NULL)) {
    notify(NOTIFY_WARNING, "Use WORD PASSWORD (hex)");
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_EM4305_READ,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .target = RFID_PROGRAM_EM4305,
                                    .timeout_ms = READ_TIMEOUT_MS,
                                    .has_password = true,
                                    .memory_address = address,
                                    .password = password};
  (void)submit(&request, RFID_VIEW_EXTRA);
}

static void em4305_write_submit(const char *text, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_EXTRA || (uintptr_t)context != s_generation)
    return;
  uint8_t address;
  uint32_t password, data;
  if (!parse_em4305_text(text, true, &address, &password, &data)) {
    notify(NOTIFY_WARNING, "Use WORD DATA PASSWORD (hex)");
    return;
  }
  s_pending_em4305 = (rfid_service_request_t){.operation = RFID_OPERATION_EM4305_WRITE,
                                              .protocol = RFID_PROTOCOL_AUTO,
                                              .target = RFID_PROGRAM_EM4305,
                                              .timeout_ms = WRITE_TIMEOUT_MS,
                                              .has_password = true,
                                              .memory_address = address,
                                              .password = password,
                                              .memory_data = data};
  s_has_pending_em4305 = true;
  msgbox_open_ex(LV_SYMBOL_WARNING,
                 "Write this EM4305 word? Keep the tag on the antenna until readback ends.",
                 "Write",
                 "Cancel",
                 em4305_write_confirm,
                 false);
}

static void em4305_write_confirm(bool confirmed) {
  if (!confirmed || !s_is_open || !s_has_pending_em4305)
    return;
  s_has_pending_em4305 = false;
  (void)submit(&s_pending_em4305, RFID_VIEW_EXTRA);
}

static void raw_capture_submit(const char *text, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_EXTRA || (uintptr_t)context != s_generation)
    return;
  bool is_psk = s_signal_mode == RFID_PROTOCOL_PSK;
  const char *suffix = is_psk ? ".psk.raw" : ".ask.raw";
  size_t length = text ? strlen(text) : 0;
  size_t suffix_length = strlen(suffix);
  if (!text || !text[0] || length + suffix_length >= sizeof(s_pending_name) ||
      (length >= 4U && !strcmp(text + length - 4U, ".raw") &&
       (length < suffix_length || strcmp(text + length - suffix_length, suffix)))) {
    notify(NOTIFY_WARNING, "Invalid RAW filename");
    return;
  }
  char name[RFID_FILE_NAME_SIZE];
  snprintf(name,
           sizeof(name),
           "%s%s",
           length >= suffix_length && !strcmp(text + length - suffix_length, suffix) ? "" : text,
           length >= suffix_length && !strcmp(text + length - suffix_length, suffix) ? text
                                                                                     : suffix);
  if (!rfid_text_raw_name_is_valid(name) ||
      rfid_text_raw_part(name) != (is_psk ? RFID_RAW_PART_PSK : RFID_RAW_PART_ASK)) {
    notify(NOTIFY_WARNING, "Use an ASK or PSK RAW filename");
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_RAW_CAPTURE,
                                    .protocol = s_signal_mode,
                                    .timeout_ms = READ_TIMEOUT_MS,
                                    .is_archive = true};
  snprintf(request.name, sizeof(request.name), "%s", name);
  (void)submit(&request, RFID_VIEW_EXTRA);
}

static void raw_emulate_submit(const char *text, void *context) {
  if (!s_is_open || s_view != RFID_VIEW_EXTRA || (uintptr_t)context != s_generation)
    return;
  if (!text || !rfid_text_raw_name_is_valid(text)) {
    notify(NOTIFY_WARNING, "Use a .raw filename");
    return;
  }
  rfid_service_request_t request = {.operation = RFID_OPERATION_RAW_EMULATE,
                                    .protocol = RFID_PROTOCOL_AUTO,
                                    .timeout_ms = READ_TIMEOUT_MS,
                                    .is_archive = true};
  snprintf(request.name, sizeof(request.name), "%s", text);
  (void)submit(&request, RFID_VIEW_EXTRA);
}

static void extra_action(rfid_extra_action_t action) {
  if ((unsigned)action >= EXTRA_COUNT)
    return;
  if (action == EXTRA_FAVORITES) {
    favorite_action(RFID_FAVORITE_LIST, 0);
    return;
  }
  if (action == EXTRA_CREATE_FOLDER) {
    keyboard_config_t config = {.title = "New folder path",
                                .min_chars = 1,
                                .max_chars = RFID_FILE_NAME_SIZE - 1U,
                                .mode = KEYBOARD_TEXT};
    keyboard_open_config(&config, folder_submit, (void *)(uintptr_t)s_generation);
    return;
  }
  if (action == EXTRA_ARCHIVE) {
    rfid_service_request_t request = {.operation = RFID_OPERATION_SEARCH,
                                      .protocol = RFID_PROTOCOL_AUTO,
                                      .is_archive = true,
                                      .query = ARCHIVE_ALL_QUERY};
    if (submit(&request, RFID_VIEW_EXTRA))
      s_requested_page = 0;
    return;
  }
  if (action == EXTRA_SEARCH) {
    open_search();
    return;
  }
  if (action == EXTRA_RAW) {
    s_is_raw_browser = true;
    if (!list_files(0))
      s_is_raw_browser = false;
    return;
  }
  if (action == EXTRA_TUNE) {
    build_view(RFID_VIEW_TUNE);
    return;
  }
  if (action == EXTRA_FIELD) {
    rfid_service_request_t request = {.operation = RFID_OPERATION_FIELD,
                                      .protocol = RFID_PROTOCOL_AUTO,
                                      .timeout_ms = RFID_FIELD_DEFAULT_MS};
    (void)submit(&request, RFID_VIEW_EXTRA);
    return;
  }
  if (action == EXTRA_CONFIG) {
    rfid_service_request_t request = {.operation = RFID_OPERATION_CONFIG,
                                      .protocol = RFID_PROTOCOL_AUTO,
                                      .target = RFID_PROGRAM_EM4305};
    (void)submit(&request, RFID_VIEW_EXTRA);
    return;
  }
  if (action == EXTRA_EM4305_READ || action == EXTRA_EM4305_WRITE) {
    keyboard_config_t config = {
        .title = action == EXTRA_EM4305_READ ? "WORD PASSWORD (hex)" : "WORD DATA PASSWORD (hex)",
        .initial = action == EXTRA_EM4305_READ ? "4 00000000" : "4 00000000 00000000",
        .min_chars = action == EXTRA_EM4305_READ ? 3U : 5U,
        .max_chars = action == EXTRA_EM4305_READ ? 31U : 40U,
        .mode = KEYBOARD_TEXT};
    keyboard_open_config(&config,
                         action == EXTRA_EM4305_READ ? em4305_read_submit : em4305_write_submit,
                         (void *)(uintptr_t)s_generation);
    return;
  }
  if (action == EXTRA_RAW_CAPTURE_ASK || action == EXTRA_RAW_CAPTURE_PSK) {
    s_signal_mode = action == EXTRA_RAW_CAPTURE_PSK ? RFID_PROTOCOL_PSK : RFID_PROTOCOL_ASK;
    keyboard_config_t config = {.title = s_signal_mode == RFID_PROTOCOL_PSK
                                             ? "RAW capture (.psk.raw)"
                                             : "RAW capture (.ask.raw)",
                                .initial = "capture",
                                .min_chars = 1U,
                                .max_chars = RFID_FILE_NAME_SIZE - sizeof(".psk.raw"),
                                .mode = KEYBOARD_FILENAME};
    keyboard_open_config(&config, raw_capture_submit, (void *)(uintptr_t)s_generation);
    return;
  }
  if (action == EXTRA_RAW_EMULATE) {
    keyboard_config_t config = {.title = "RAW replay (.raw)",
                                .initial = "",
                                .min_chars = sizeof(".raw"),
                                .max_chars = RFID_FILE_NAME_SIZE - 1U,
                                .mode = KEYBOARD_FILENAME};
    keyboard_open_config(&config, raw_emulate_submit, (void *)(uintptr_t)s_generation);
    return;
  }
  bool is_psk = action == EXTRA_READ_PSK || action == EXTRA_SIGNAL_PSK || action == EXTRA_SAVE_PSK;
  s_signal_mode = is_psk ? RFID_PROTOCOL_PSK : RFID_PROTOCOL_ASK;
  if (action == EXTRA_READ_ASK || action == EXTRA_READ_PSK) {
    rfid_service_request_t request = {
        .operation = RFID_OPERATION_READ, .protocol = s_signal_mode, .timeout_ms = READ_TIMEOUT_MS};
    (void)submit(&request, RFID_VIEW_EXTRA);
  } else if (action == EXTRA_SAVE_ASK || action == EXTRA_SAVE_PSK) {
    open_report_editor(is_psk ? "PSK" : "ASK");
  } else {
    signal_submit(NULL, (void *)(uintptr_t)s_generation);
  }
}

static void write_confirm(bool confirmed) {
  if (!confirmed || !s_is_open || s_view != RFID_VIEW_WRITE)
    return;
  rfid_service_request_t request = {
      .operation = RFID_OPERATION_WRITE,
      .protocol = s_record.protocol,
      .record = s_record,
      .timeout_ms = WRITE_TIMEOUT_MS,
      .target = (rfid_program_target_t)menu_component_get_selected(&s_menu)};
  (void)submit(&request, RFID_VIEW_WRITE);
}

static void delete_confirm(bool confirmed) {
  if (!confirmed || !s_is_open || s_view != RFID_VIEW_RECORD || !s_has_file)
    return;
  rfid_service_request_t request = {.operation = RFID_OPERATION_DELETE,
                                    .protocol = RFID_PROTOCOL_AUTO};
  snprintf(request.name, sizeof(request.name), "%s", s_name);
  (void)submit(&request, RFID_VIEW_RECORD);
}

static void paint_tuning(void) {
  static const char *const steps[TUNE_STEP_COUNT] = {"+Coarse", "+Fine", "-Fine", "-Coarse"};
  char text[TUNE_TEXT_SIZE];
  snprintf(text, sizeof(text), "%lu", (unsigned long)s_drive.frequency_hz);
  menu_component_set_selector_value(&s_menu, TUNE_FREQUENCY, text);
  snprintf(text,
           sizeof(text),
           "%u.%u%%",
           s_drive.duty_permille / TENTHS_PER_PERCENT,
           s_drive.duty_permille % TENTHS_PER_PERCENT);
  menu_component_set_selector_value(&s_menu, TUNE_DUTY, text);
  menu_component_set_selector_value(&s_menu, TUNE_STEP, steps[s_step]);
  rfid_timing_t preview;
  rfid_timing_text_t model;
  if (rfid_timing_preview(
          RFID_TIMING_TARGET, s_drive.frequency_hz, s_drive.duty_permille, &preview) == ESP_OK &&
      rfid_timing_format(preview.divider_q8, preview.high_ticks, &model) == ESP_OK) {
    snprintf(text, sizeof(text), "%u", preview.divider_q8);
    menu_component_set_selector_value(&s_menu, TUNE_DIVIDER, text);
    snprintf(text, sizeof(text), "%u", preview.high_ticks);
    menu_component_set_selector_value(&s_menu, TUNE_HIGH, text);
    lv_label_set_text(s_menu.val_labels[TUNE_ESTIMATED_HZ], model.hz);
    lv_label_set_text_fmt(s_menu.val_labels[TUNE_ESTIMATED_DUTY], "%s%%", model.duty_percent);
  } else {
    for (int row = TUNE_DIVIDER; row <= TUNE_ESTIMATED_DUTY; row++) {
      lv_label_set_text(s_menu.val_labels[row], "--");
    }
  }
  if (s_view != RFID_VIEW_TUNING)
    return;
  const rfid_service_field_t *field = &s_status.field;
  bool pending = s_is_adjustment_new || rfid_service_adjustment_pending(&s_status) ||
                 !field->windows || field->drive.frequency_hz != s_drive.frequency_hz ||
                 field->drive.duty_permille != s_drive.duty_permille;
  if (s_waiting_for_setting != pending) {
    s_waiting_for_setting = pending;
    menu_component_set_hint(&s_menu, pending ? "Pending   BACK stop" : "L/R adjust   BACK stop");
  }
  if (!field->windows) {
    lv_label_set_text(s_menu.val_labels[TUNE_ACTION], "Waiting");
    lv_label_set_text(s_menu.val_labels[TUNE_APPLIED], "--");
    lv_label_set_text(s_menu.val_labels[TUNE_APPLIED_DUTY], "--");
    lv_label_set_text(s_menu.val_labels[TUNE_TIMER_HZ], "--");
    lv_label_set_text(s_menu.val_labels[TUNE_TIMER_DUTY], "--");
    lv_label_set_text(s_menu.val_labels[TUNE_EDGES], "--");
  } else {
    lv_label_set_text_fmt(
        s_menu.val_labels[TUNE_ACTION], "%lu Hz", (unsigned long)field->measured_hz);
    lv_label_set_text_fmt(
        s_menu.val_labels[TUNE_APPLIED], "%lu", (unsigned long)field->drive.frequency_hz);
    lv_label_set_text_fmt(s_menu.val_labels[TUNE_APPLIED_DUTY],
                          "%u.%u%%",
                          field->drive.duty_permille / TENTHS_PER_PERCENT,
                          field->drive.duty_permille % TENTHS_PER_PERCENT);
    lv_label_set_text_fmt(
        s_menu.val_labels[TUNE_TIMER_HZ], "%lu", (unsigned long)field->timer.frequency_hz);
    lv_label_set_text_fmt(s_menu.val_labels[TUNE_TIMER_DUTY],
                          "%u.%u%%",
                          field->timer.duty_permille / TENTHS_PER_PERCENT,
                          field->timer.duty_permille % TENTHS_PER_PERCENT);
    lv_label_set_text_fmt(s_menu.val_labels[TUNE_EDGES], "%lu", (unsigned long)field->data_edges);
  }
  lv_label_set_text_fmt(s_menu.val_labels[TUNE_WINDOWS], "%u", (unsigned)field->windows);
}

static void change_tuning(int index, int direction) {
  if (index == TUNE_STEP) {
    s_step = ((int)s_step + direction + TUNE_STEP_COUNT) % TUNE_STEP_COUNT;
    paint_tuning();
    return;
  }
  if (index != TUNE_FREQUENCY && index != TUNE_DUTY && index != TUNE_DIVIDER && index != TUNE_HIGH)
    return;
  bool coarse = s_step == TUNE_PLUS_COARSE || s_step == TUNE_MINUS_COARSE;
  rfid_service_drive_t next = s_drive;
  if (index == TUNE_DIVIDER || index == TUNE_HIGH) {
    int16_t delta = direction * (coarse ? TUNE_COARSE_TICKS : 1);
    if (rfid_timing_step(&next, index == TUNE_DIVIDER, delta) != ESP_OK) {
      ESP_LOGW(TAG, "Invalid carrier timer settings");
      led_signal_warning();
      notify(NOTIFY_WARNING, "Invalid timer settings");
      return;
    }
  } else if (index == TUNE_FREQUENCY) {
    int32_t hz = (int32_t)next.frequency_hz + direction * (coarse ? TUNE_COARSE_HZ : 1);
    if (hz < (int32_t)LF_RFID_MIN_HZ)
      hz = LF_RFID_MIN_HZ;
    if (hz > (int32_t)LF_RFID_MAX_HZ)
      hz = LF_RFID_MAX_HZ;
    next.frequency_hz = (uint32_t)hz;
  } else {
    int32_t duty = (int32_t)next.duty_permille + direction * (coarse ? TUNE_COARSE_PERMILLE : 1);
    if (duty < (int32_t)LF_RFID_MIN_DUTY_PERMILLE)
      duty = LF_RFID_MIN_DUTY_PERMILLE;
    if (duty > (int32_t)LF_RFID_MAX_DUTY_PERMILLE)
      duty = LF_RFID_MAX_DUTY_PERMILLE;
    next.duty_permille = (uint16_t)duty;
  }
  if (next.frequency_hz == s_drive.frequency_hz && next.duty_permille == s_drive.duty_permille)
    return;
  if (s_view == RFID_VIEW_TUNING) {
    if (s_status.stage != RFID_STAGE_READING)
      return;
    esp_err_t error = rfid_service_adjust(RFID_CLIENT_UI, s_ticket, &next);
    if (error != ESP_OK) {
      ESP_LOGW(TAG, "Carrier adjustment refused: %s", esp_err_to_name(error));
      led_signal_warning();
      notify(NOTIFY_WARNING, "Adjustment refused");
      return;
    }
    s_is_adjustment_new = true;
  }
  s_drive = next;
  paint_tuning();
}

static void open_protocols(void) {
  s_picker_origin = s_view;
  rfid_protocol_id_t current = s_view == RFID_VIEW_READ ? s_read_protocol : s_manual_protocol;
  s_protocol_start =
      current != RFID_PROTOCOL_AUTO && current >= PROTOCOLS_PER_PAGE ? PROTOCOLS_PER_PAGE : 0;
  build_view(RFID_VIEW_PROTOCOLS);
}

static void protocol_confirm(bool confirmed) {
  rfid_protocol_id_t protocol = s_pending_protocol;
  s_pending_protocol = RFID_PROTOCOL_AUTO;
  if (!confirmed || !s_is_open || protocol >= RFID_PROTOCOL_COUNT ||
      (s_view != RFID_VIEW_MANUAL &&
       !(s_view == RFID_VIEW_PROTOCOLS && s_picker_origin == RFID_VIEW_MANUAL)))
    return;
  if (protocol != s_manual_protocol) {
    clear_record();
    s_manual_protocol = protocol;
    s_record.protocol = protocol;
    s_record.length = rfid_protocol_info(protocol)->data_size;
  }
  build_view(RFID_VIEW_MANUAL);
}

static void select_protocol(rfid_protocol_id_t protocol) {
  rfid_view_t origin = s_view == RFID_VIEW_PROTOCOLS ? s_picker_origin : s_view;
  if (origin == RFID_VIEW_READ) {
    s_read_protocol = protocol;
    build_view(RFID_VIEW_READ);
  } else if (origin == RFID_VIEW_MANUAL) {
    s_pending_protocol = protocol;
    if (s_hex[0] && protocol != s_manual_protocol) {
      msgbox_open_ex(LV_SYMBOL_WARNING,
                     "Changing protocol clears the entered data.",
                     "Change",
                     "Keep",
                     protocol_confirm,
                     false);
    } else {
      protocol_confirm(true);
    }
  }
}

static void change_protocol(int delta) {
  if (s_view == RFID_VIEW_PROTOCOLS) {
    int start = delta > 0 ? PROTOCOLS_PER_PAGE : 0;
    if (s_protocol_start == start)
      return;
    s_protocol_start = start;
    build_view(RFID_VIEW_PROTOCOLS);
  } else if (s_view == RFID_VIEW_READ) {
    int value = s_read_protocol == RFID_PROTOCOL_AUTO ? RFID_PROTOCOL_COUNT : (int)s_read_protocol;
    value = (value + delta + RFID_PROTOCOL_COUNT + 1) % (RFID_PROTOCOL_COUNT + 1);
    select_protocol(value == RFID_PROTOCOL_COUNT ? RFID_PROTOCOL_AUTO : value);
  } else if (s_view == RFID_VIEW_MANUAL) {
    select_protocol(((int)s_manual_protocol + delta + RFID_PROTOCOL_COUNT) % RFID_PROTOCOL_COUNT);
  }
}

static void change_name_style(int delta) {
  int next = (int)s_name_style + delta + RFID_NAME_COUNT;
  s_name_style = (rfid_name_style_t)(next % RFID_NAME_COUNT);
  build_view(RFID_VIEW_RECORD);
}

static void activate(int index) {
  if (s_view == RFID_VIEW_HOME) {
    if (index == 0)
      build_view(RFID_VIEW_READ);
    else if (index == HOME_SAVED_INDEX)
      list_files(0);
    else if (index == 3)
      build_view(RFID_VIEW_EXTRA);
    else {
      s_has_file = false;
      s_hex[0] = '\0';
      memset(s_record.data, 0, sizeof(s_record.data));
      build_view(RFID_VIEW_MANUAL);
    }
  } else if (s_view == RFID_VIEW_PROTOCOLS) {
    if (index == s_menu.item_count - 1) {
      change_protocol(s_protocol_start ? -1 : 1);
    } else if (s_picker_origin == RFID_VIEW_READ && !s_protocol_start) {
      select_protocol(index ? index - 1 : RFID_PROTOCOL_AUTO);
    } else {
      select_protocol(s_protocol_start + index);
    }
  } else if (s_view == RFID_VIEW_EXTRA) {
    extra_action((rfid_extra_action_t)index);
  } else if (s_view == RFID_VIEW_PATHS) {
    select_match(index);
  } else if (s_view == RFID_VIEW_FAVORITES) {
    select_favorite(index);
  } else if (s_view == RFID_VIEW_PATH) {
    path_action(index);
  } else if (s_view == RFID_VIEW_REVIEW) {
    review_action(index);
  } else if (s_view == RFID_VIEW_TUNE || s_view == RFID_VIEW_TUNING) {
    if (index != TUNE_ACTION) {
      bool decrease =
          index != TUNE_STEP && (s_step == TUNE_MINUS_FINE || s_step == TUNE_MINUS_COARSE);
      change_tuning(index, decrease ? -1 : 1);
    } else if (s_view == RFID_VIEW_TUNING) {
      finish_job();
    } else {
      rfid_service_request_t request = {.operation = RFID_OPERATION_TUNE,
                                        .protocol = RFID_PROTOCOL_AUTO,
                                        .timeout_ms = RFID_TUNE_DEFAULT_MS,
                                        .drive = s_drive};
      (void)submit(&request, RFID_VIEW_TUNE);
    }
  } else if (s_view == RFID_VIEW_REPORT) {
    if (can_analyze_pair() && index == (s_is_archive ? ARCHIVE_PATH_ROWS : 1)) {
      rfid_service_request_t request = {.operation = RFID_OPERATION_RAW_PAIR,
                                        .protocol = RFID_PROTOCOL_AUTO,
                                        .is_archive = s_is_archive};
      strcpy(request.name, s_pending_name);
      strcpy(request.folder, s_pending_folder);
      (void)submit(&request, s_job_origin);
    } else if (s_has_file && s_status.operation == RFID_OPERATION_INFO) {
      msgbox_open_info(ICON_RFID,
                       rfid_protocol_info(s_record.protocol)->name,
                       s_hex,
                       current_theme.border_accent);
    } else {
      build_view(s_job_origin);
    }
  } else if (s_view == RFID_VIEW_READ) {
    if (index == 0)
      open_protocols();
    else {
      rfid_service_request_t request = {.operation = RFID_OPERATION_READ,
                                        .protocol = s_read_protocol,
                                        .timeout_ms = READ_TIMEOUT_MS};
      (void)submit(&request, RFID_VIEW_READ);
    }
  } else if (s_view == RFID_VIEW_FILES) {
    if (s_files.count && !s_refresh_files && index == s_menu.item_count - 1 - !!*s_folder) {
      keyboard_config_t config = {.title = "Exact file or folder",
                                  .initial = "",
                                  .min_chars = 1,
                                  .max_chars = RFID_FILE_NAME_SIZE - 1U,
                                  .mode = KEYBOARD_FILENAME};
      keyboard_open_config(&config, find_submit, (void *)(uintptr_t)s_generation);
      return;
    }
    if (*s_folder) {
      if (index == 0) {
        parent_folder();
        return;
      }
      if (index == s_menu.item_count - 1) {
        build_view(RFID_VIEW_HOME);
        return;
      }
      index--;
    }
    if (!s_menu.item_count || s_refresh_files || (!s_files.count && !s_page)) {
      list_files(0);
      return;
    }
    if (!s_files.count && index == 0)
      return;
    if (index < s_files.count && s_files.is_folder[index]) {
      char path[RFID_FILE_NAME_SIZE];
      int size = snprintf(
          path, sizeof(path), "%s%s%s", s_folder, *s_folder ? "/" : "", s_files.names[index]);
      if (size <= 0 || (size_t)size >= sizeof(path)) {
        notify(NOTIFY_WARNING, "Folder path too long");
        return;
      }
      (void)list_folder(path, 0);
      return;
    }
    if (index < s_files.count) {
      rfid_service_request_t request = {.operation = RFID_OPERATION_LOAD,
                                        .protocol = RFID_PROTOCOL_AUTO};
      if (s_is_raw_browser)
        request.operation = RFID_OPERATION_RAW_ANALYZE;
      snprintf(request.name, sizeof(request.name), "%s", s_files.names[index]);
      (void)submit(&request, RFID_VIEW_FILES);
      return;
    }
    int action = index - (s_files.count ? s_files.count : 1);
    if (s_files.count && s_files.has_more && action-- == 0) {
      next_page();
    } else if (s_page && action == 0) {
      list_files(s_page - 1U);
    } else {
      list_files(s_page);
    }
  } else if ((s_view == RFID_VIEW_MANUAL && index == MANUAL_LAYOUT_INDEX) ||
             (s_view == RFID_VIEW_RECORD && index == RECORD_LAYOUT_INDEX)) {
    rfid_service_request_t request = {.operation = RFID_OPERATION_LAYOUT,
                                      .protocol = s_record.protocol};
    (void)submit(&request, s_view);
  } else if (s_view == RFID_VIEW_MANUAL) {
    if (index == 0)
      open_protocols();
    else if (index == 1) {
      keyboard_config_t config = {.title = "RFID data (hex)",
                                  .initial = s_hex,
                                  .min_chars = s_record.length * HEX_PER_BYTE,
                                  .max_chars = s_record.length * HEX_PER_BYTE,
                                  .mode = KEYBOARD_HEX};
      keyboard_open_config(&config, hex_submit, (void *)(uintptr_t)s_generation);
    } else if (strlen(s_hex) == s_record.length * HEX_PER_BYTE) {
      s_record_origin = RFID_VIEW_MANUAL;
      build_view(RFID_VIEW_RECORD);
    } else
      notify(NOTIFY_WARNING, "Enter complete protocol data first");
  } else if (s_view == RFID_VIEW_RECORD) {
    if (index == s_menu.item_count - 1) {
      change_name_style(1);
    } else if (index == 0 || index == 1)
      msgbox_open_info(ICON_RFID,
                       rfid_protocol_info(s_record.protocol)->name,
                       s_hex,
                       current_theme.border_accent);
    else if (index == 2) {
      rfid_service_request_t request = {
          .operation = RFID_OPERATION_EMULATE, .protocol = s_record.protocol, .record = s_record};
      (void)submit(&request, RFID_VIEW_RECORD);
    } else if (index == 3)
      build_view(RFID_VIEW_WRITE);
    else if (index == 4) {
      char suggested[RFID_FILE_NAME_SIZE];
      esp_err_t error = rfid_service_suggest_name_style(
          s_record.protocol, s_name_style, suggested, sizeof(suggested));
      if (error != ESP_OK) {
        ESP_LOGW(TAG, "Name suggestion: %s", esp_err_to_name(error));
        led_signal_warning();
        notify(NOTIFY_WARNING,
               error == ESP_ERR_INVALID_STATE ? "Set the clock or change style"
                                              : "Name suggestion unavailable");
        return;
      }
      open_name_editor(false, suggested);
    } else if (index == RECORD_INFO_INDEX) {
      rfid_service_request_t request = {
          .operation = RFID_OPERATION_INFO, .protocol = s_record.protocol, .record = s_record};
      (void)submit(&request, RFID_VIEW_RECORD);
    } else if (index == RECORD_EDIT_INDEX) {
      keyboard_config_t config = {.title = "Edit RFID data",
                                  .initial = s_hex,
                                  .min_chars = s_record.length * HEX_PER_BYTE,
                                  .max_chars = s_record.length * HEX_PER_BYTE,
                                  .mode = KEYBOARD_HEX};
      keyboard_open_config(&config, hex_submit, (void *)(uintptr_t)s_generation);
    } else if (index == RECORD_FILE_OR_RETRY_INDEX && !s_has_file) {
      retry_prompt();
    } else if (index == RECORD_FILE_OR_RETRY_INDEX && s_has_file) {
      open_name_editor(true, s_name);
    } else if (index == RECORD_DELETE_INDEX && s_has_file) {
      confirm_file_change(true);
    }
  } else if (s_view == RFID_VIEW_WRITE) {
    msgbox_open_ex(LV_SYMBOL_WARNING,
                   "Write this record to an unlocked blank tag? Keep it on the antenna until "
                   "verification ends.",
                   "Write",
                   "Cancel",
                   write_confirm,
                   false);
  } else if (s_view == RFID_VIEW_JOB)
    finish_job();
}

static void input(const input_event_t *event, void *context) {
  (void)context;
  if (!s_is_open || keyboard_is_open() || msgbox_is_open() || ui_input_is_locked())
    return;
  bool is_press = event->action == INPUT_ACTION_PRESS;
  if (!is_press && event->action != INPUT_ACTION_REPEAT)
    return;
  if (s_view == RFID_VIEW_JOB || is_read_result()) {
    if (event->button == INPUT_BTN_UP || event->button == INPUT_BTN_DOWN) {
      browse_events(event->button == INPUT_BTN_UP);
    } else if (is_press && event->button == INPUT_BTN_LEFT && is_read_result())
      retry_prompt();
    else if (is_press && event->button == INPUT_BTN_LEFT && s_can_inspect_file)
      inspect_failed_file();
    else if (is_press && event->button == INPUT_BTN_RIGHT && is_read_result())
      finish_job();
    else if (is_press && event->button == INPUT_BTN_OK)
      finish_job();
    else if (is_press && event->button == INPUT_BTN_BACK) {
      if (s_is_job_active)
        (void)rfid_service_stop(s_ticket);
      else if (s_is_return_pending)
        return_after_success();
      else if (is_read_result())
        discard_prompt();
      else if (!s_from_files && s_status.operation == RFID_OPERATION_LOAD) {
        s_selection[RFID_VIEW_HOME] = HOME_SAVED_INDEX;
        build_view(RFID_VIEW_HOME);
      } else
        build_view(s_job_origin);
    }
    return;
  }
  if (event->button == INPUT_BTN_DOWN)
    menu_component_next(&s_menu);
  else if (event->button == INPUT_BTN_UP)
    menu_component_prev(&s_menu);
  else if (event->button == INPUT_BTN_RIGHT && s_view == RFID_VIEW_FILES && is_press)
    file_actions(menu_component_get_selected(&s_menu));
  else if ((event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT) &&
           s_view == RFID_VIEW_RECORD &&
           menu_component_get_selected(&s_menu) == s_menu.item_count - 1)
    change_name_style(event->button == INPUT_BTN_LEFT ? -1 : 1);
  else if ((event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT) &&
           (s_view == RFID_VIEW_TUNE || s_view == RFID_VIEW_TUNING))
    change_tuning(menu_component_get_selected(&s_menu), event->button == INPUT_BTN_LEFT ? -1 : 1);
  else if ((event->button == INPUT_BTN_LEFT || event->button == INPUT_BTN_RIGHT) &&
           (s_view == RFID_VIEW_PROTOCOLS ||
            (menu_component_get_selected(&s_menu) == 0 &&
             (s_view == RFID_VIEW_READ || s_view == RFID_VIEW_MANUAL))))
    change_protocol(event->button == INPUT_BTN_LEFT ? -1 : 1);
  else if (event->button == INPUT_BTN_OK && is_press)
    activate(menu_component_get_selected(&s_menu));
  else if (event->button == INPUT_BTN_BACK && is_press) {
    if (s_view == RFID_VIEW_PROTOCOLS) {
      build_view(s_picker_origin);
    } else if (s_view == RFID_VIEW_PATHS || s_view == RFID_VIEW_FAVORITES) {
      release_result();
      build_view(RFID_VIEW_EXTRA);
    } else if (s_view == RFID_VIEW_PATH) {
      build_view(s_path_origin);
    } else if (s_view == RFID_VIEW_REVIEW) {
      review_action(REVIEW_CANCEL);
    } else if (s_view == RFID_VIEW_TUNING) {
      finish_job();
    } else if (s_view == RFID_VIEW_TUNE) {
      build_view(RFID_VIEW_EXTRA);
    } else if (s_view == RFID_VIEW_REPORT) {
      build_view(s_job_origin);
    } else if (s_view == RFID_VIEW_RECORD) {
      if (!s_from_files && s_record_origin == RFID_VIEW_FILES && s_refresh_files && s_has_file &&
          locate_entry(s_name, true)) {
        s_open_after_list = true;
        return;
      }
      if (!s_has_file &&
          (s_record_origin == RFID_VIEW_READ || s_record_origin == RFID_VIEW_EXTRA)) {
        build_view(RFID_VIEW_RESULT);
      } else {
        build_view(s_record_origin);
      }
    } else if (s_view == RFID_VIEW_WRITE)
      build_view(RFID_VIEW_RECORD);
    else if (s_view == RFID_VIEW_FILES && *s_folder)
      parent_folder();
    else if (s_view == RFID_VIEW_FILES && s_is_raw_browser) {
      release_result();
      clear_history();
      s_files = (rfid_file_page_t){0};
      s_page = 0;
      s_has_page = false;
      s_selection[RFID_VIEW_FILES] = 0;
      build_view(RFID_VIEW_EXTRA);
    } else if (s_view == RFID_VIEW_HOME) {
      ui_rfid_menu_stop();
      ui_switch_screen(s_from_files ? SCREEN_FILES : SCREEN_MENU);
    } else
      build_view(RFID_VIEW_HOME);
  }
}
