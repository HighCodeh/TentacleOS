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

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifndef RFID_TEST_FATFS
#include "cmd_rfid_native.h"
#include "console_editor.h"
#include "esp_console.h"
#endif
#include "freertos/FreeRTOS.h"
#include "host_link_files.h"
#include "host_link_rfid.h"
#include "lf_rfid.h"
#include "led_control.h"
#include "rfid_program.h"
#include "rfid_service.h"
#include "rfid_favorites.h"
#include "spi_protocol.h"
#include "sys_time.h"

sys_time_state_t sys_time_state(void) { return SYS_TIME_STATE_SYNCED; }
bool sys_time_format_local(char *out, size_t size, const char *format) {
  assert(!strcmp(format, "%Y-%m-%d_%H,%M,%S"));
  struct tm local = {.tm_year=126, .tm_mon=11, .tm_mday=21, .tm_hour=23, .tm_min=30};
  return strftime(out, size, format, &local) != 0;
}

static bool s_power, s_storage;
static int64_t s_clock_us;
#ifndef RFID_TEST_FATFS
#define SIGNAL_POLL_MS 5U
void rfid_diagnostic_expect(rfid_operation_t operation);
void rfid_diagnostic_no_field(void);
void rfid_diagnostic_inject_high(int pin);
static bool s_diagnostics, s_live, s_joinable, s_drain, s_test_outputs;
static bool s_shutdown_test, s_shutdown_latched, s_hold_pin, s_hold_signal;
static unsigned s_output_case, s_resume_window;

static bool prepare_output_check(rfid_operation_t operation) {
  const int pins[] = {2, 2, 11, 11, 0, 0};
  assert(s_output_case < sizeof(pins) / sizeof(pins[0]));
  assert(operation == (s_output_case % 2 ? RFID_OPERATION_TUNE : RFID_OPERATION_FIELD));
  int pin = pins[s_output_case++];
  rfid_diagnostic_inject_high(pin);
  return pin != 0;
}
static pthread_t s_thread;
static pthread_mutex_t s_gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_changed = PTHREAD_COND_INITIALIZER;
static unsigned s_window, s_pause_at;
static void (*s_entry)(void *);

static void *worker_entry(void *arg) {
  s_entry(arg);
  return NULL;
}

// Pause at a counter sample or storage yield in the production worker.
static void advance_to(unsigned window) {
  assert(s_joinable && window > s_pause_at);
  pthread_mutex_lock(&s_gate);
  s_pause_at = window;
  pthread_cond_broadcast(&s_changed);
  while (s_window < window) pthread_cond_wait(&s_changed, &s_gate);
  pthread_mutex_unlock(&s_gate);
  assert(s_power && rfid_service_is_active());
}

static void release_worker(void) {
  if (!s_joinable) return;
  pthread_mutex_lock(&s_gate);
  s_drain = true;
  pthread_cond_broadcast(&s_changed);
  pthread_mutex_unlock(&s_gate);
  assert(pthread_join(s_thread, NULL) == 0);
  s_joinable = false;
  assert(!s_storage && !s_power && !rfid_service_is_active());
}
#endif

int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                            unsigned priority, void *out, unsigned core) {
  assert(!strcmp(name, "rfid") && stack && !out && priority && !core);
  assert(rfid_service_is_active());
#ifndef RFID_TEST_FATFS
  if (s_live) {
    assert(!s_joinable);
    s_window = 0;
    s_pause_at = s_hold_pin ? 0 : 1;
    s_entry = fn;
    s_drain = false;
    assert(pthread_create(&s_thread, NULL, worker_entry, arg) == 0);
    s_joinable = true;
    return pdPASS;
  }
#endif
  // The worker may finish on the other core before task creation returns.
  fn(arg);
  assert(!rfid_service_is_active() && !s_power && !s_storage);
  return pdPASS;
}
void vTaskDelete(void *task) { assert(!task); }
void vTaskDelay(unsigned ticks) {
#ifndef RFID_TEST_FATFS
  if (s_live) {
    assert(ticks == (s_storage ? 1U : s_hold_signal ? SIGNAL_POLL_MS : RFID_FIELD_SAMPLE_MS));
    pthread_mutex_lock(&s_gate);
    ++s_window;
    pthread_cond_broadcast(&s_changed);
    while (!s_drain && s_window >= s_pause_at) pthread_cond_wait(&s_changed, &s_gate);
    pthread_mutex_unlock(&s_gate);
  }
#endif
  s_clock_us += (int64_t)ticks * 1000;
}
int64_t esp_timer_get_time(void) { return s_clock_us; }
const char *esp_err_to_name(int error) { return error == ESP_OK ? "ESP_OK" : "fixture"; }
static uint32_t s_indicator;
void led_set_activity(uint32_t source, bool active) {
  assert(s_power && !(source & ~LED_ACTIVITY_RFID_MASK));
  if (active) s_indicator |= source;
  else s_indicator &= ~source;
}
void led_signal_info(void) {}
void led_signal_error(void) {}
void led_signal_warning(void) {}
void *heap_caps_malloc(size_t size, unsigned caps) {
  assert(caps == 3);
#ifndef RFID_TEST_FATFS
  // Hold the card lease just after the directory lookup and before changing the index.
  if (s_hold_pin && s_live && size == sizeof(rfid_favorites_catalog_t)) {
    assert(s_storage && s_power);
    vTaskDelay(1);
  }
  if (s_diagnostics) assert(size <= 65536);
  else
#endif
  assert(size <= RFID_FILE_TEXT_MAX + 1 || size == sizeof(rfid_file_page_t) ||
         size == sizeof(rfid_file_paths_t) || size == sizeof(rfid_favorites_catalog_t));
  return malloc(size);
}
void *heap_caps_calloc(size_t n, size_t size, unsigned caps) {
  assert(caps == 3);
  return calloc(n, size);
}
int power_manager_no_sleep_acquire(void) {
  assert(!s_power);
  s_power = true;
  return ESP_OK;
}
int power_manager_no_sleep_release(void) {
  assert(s_power && !s_storage && !s_indicator);
  s_power = false;
  return ESP_OK;
}
bool host_link_operations_are_idle(void) { return !rfid_service_is_active(); }
bool vfs_sdcard_try_acquire(void) {
  assert(s_power && !s_storage);
  s_storage = true;
  return true;
}
bool vfs_sdcard_is_mounted(void) { return s_storage; }
void vfs_sdcard_release(void) { assert(s_storage);s_storage = false; }
#ifdef RFID_TEST_FATFS
void rfid_fatfs_start(const char *format, const char *scenario);
void rfid_fatfs_remount(void);
void rfid_fatfs_finish(void);
#else
// Link the IDF tokenizer without depending on the UART and USB HAL headers.
size_t esp_console_split_argv(char *line, char **argv, size_t argv_size);
void rfid_transport_check(const uint8_t *data, size_t length, bool response);
void rfid_session_run(bool ble);

void rfid_session_release_worker(void) {
  release_worker();
  s_live = false;
  s_diagnostics = false;
}

#define SIGNED_START_SIZE 12U
#define SIGNED_DURATION_OFFSET 4U
#define SIGNED_FIELD_PAUSE_MS 5000U
#define SIGNED_FIELD_PAUSE_WINDOW 2U
#define FAVORITE_ACTION_OFFSET 12U
#define PIN_PAUSE_WINDOW 1U

// Keep the worker alive through a signed STOP, including one pending reply.
uint8_t rfid_session_dispatch(host_rf_request_t *request) {
  bool is_pin = s_hold_pin && !s_joinable && request->command == SPI_ID_RFID_START &&
                request->length > FAVORITE_ACTION_OFFSET &&
                request->payload[1] == RFID_OPERATION_FAVORITES &&
                request->payload[FAVORITE_ACTION_OFFSET] == RFID_FAVORITE_PIN;
  if (is_pin) s_live = true;
  bool is_start = request->command == SPI_ID_RFID_START &&
                  request->length >= SIGNED_START_SIZE && !s_joinable;
  rfid_operation_t operation = is_start ? request->payload[1] : RFID_OPERATION_COUNT;
  bool is_diagnostic = operation == RFID_OPERATION_FIELD || operation == RFID_OPERATION_SIGNAL ||
                       operation == RFID_OPERATION_CONFIG;
  if (is_diagnostic) {
    uint32_t duration = 0;
    memcpy(&duration, request->payload + SIGNED_DURATION_OFFSET, sizeof(duration));
    s_diagnostics = true;
    s_live = (operation == RFID_OPERATION_FIELD && duration == SIGNED_FIELD_PAUSE_MS) ||
             (operation == RFID_OPERATION_SIGNAL && s_hold_signal);
    rfid_diagnostic_expect(operation);
  }
  uint8_t status = host_rfid_handle(request);
  if (is_pin) {
    assert(status == SPI_STATUS_OK);
    advance_to(PIN_PAUSE_WINDOW);
    assert(s_storage);
  } else if (is_diagnostic) {
    assert(status == SPI_STATUS_OK);
    if (s_live) advance_to(SIGNED_FIELD_PAUSE_WINDOW);
    else {
      s_diagnostics = false;
      if (operation == RFID_OPERATION_SIGNAL) {
        uint32_t ticket = 0;
        rfid_service_snapshot_t state;
        assert(request->out_length == sizeof(ticket));
        memcpy(&ticket, request->out, sizeof(ticket));
        assert(rfid_service_status(ticket, &state) == ESP_OK);
        if (state.error == RFID_FILE_ERR_REPORT_IN_USE) {
          assert(!state.pulses && state.stage == RFID_STAGE_FAILED);
          rfid_diagnostic_no_field();
        }
      }
    }
  } else if (s_joinable && request->command == SPI_ID_RFID_STOP && status == SPI_STATUS_OK) {
    assert(request->out_length == 1 && request->out[0]);
    rfid_session_release_worker();
  }
  return status;
}

const char *console_editor_cwd(void) { abort(); }
void esp_console_get_completion(const char *line, linenoiseCompletions *out) {
  (void)line;(void)out;abort();
}
const char *esp_console_get_hint(const char *line, int *color, int *bold) {
  (void)line;(void)color;(void)bold;abort();
}

static const char *s_keys;
static ssize_t read_key(int fd, void *byte, size_t count) {
  (void)fd;
  assert(count == 1 && s_keys && *s_keys);
  *(char *)byte = *s_keys++;
  return 1;
}

static void console_interrupt(void) {
  linenoiseSetDumbMode(1);
  linenoiseSetReadFunction(read_key);
  console_editor_init();
  char commands[][48] = {"rfid detect 15000", "rfid detect 15000",
                         "rfid raw_list", "rfid raw_analyze Bench.raw", "rfid raw_locate Bench.raw"};
  for (unsigned round = 0; round < sizeof(commands) / sizeof(commands[0]); ++round) {
    char *command = commands[round], *argv[4];
    size_t count = esp_console_split_argv(command, argv, sizeof(argv) / sizeof(argv[0]));
    assert(count == (round == 2 ? 2 : 3));
    if (round < 2) rfid_diagnostic_expect(RFID_OPERATION_FIELD);
    assert(cmd_rfid_native_run((int)count, argv) == 0);
    advance_to(2);
    assert(s_storage == (round >= 2));
    s_keys = "x\x03\n";
    char *line = linenoise("highboy>  ");
    assert(line && !strcmp(line, "x") && !*s_keys);
    linenoiseFree(line);
    advance_to(3);
    s_keys = "\x03";
    assert(!linenoise("highboy>  ") && !*s_keys && rfid_service_is_active());
    release_worker();
    char *job[] = {"rfid", "job"};
    assert(cmd_rfid_native_run(2, job) == 0);
    assert(!cmd_rfid_native_interrupt());
  }
  assert(rfid_service_shutdown() == ESP_OK);
  char *off[] = {"rfid", "off"};
  rfid_diagnostic_inject_high(11);
  assert(cmd_rfid_native_run(2, off) == 1);
  rfid_diagnostic_inject_high(0);
  assert(!cmd_rfid_native_run(2, off));
  char *detect[] = {"rfid", "detect", "15000"};
  assert(cmd_rfid_native_run(3, detect) == 1 && !rfid_service_is_active());
  assert(!s_power && !s_storage && !s_joinable);
  linenoiseHistoryFree();
}

static void console_reports(void) {
  char line[192], *args[8];
  bool expect_failed_job = false;
  while (fgets(line, sizeof(line), stdin)) {
    char *end = strchr(line, '\n');
    assert(end);
    *end = '\0';
    size_t count = esp_console_split_argv(line, args, sizeof(args) / sizeof(args[0]));
    assert(count >= 2 && !strcmp(args[0], "rfid"));
    if (s_diagnostics && !strcmp(args[1], "config")) {
      rfid_diagnostic_expect(RFID_OPERATION_CONFIG);
    } else if (s_diagnostics && !strcmp(args[1], "signal")) {
      rfid_diagnostic_expect(RFID_OPERATION_SIGNAL);
    } else if (s_diagnostics && !strcmp(args[1], "detect")) {
      rfid_diagnostic_expect(RFID_OPERATION_FIELD);
    } else if (s_diagnostics && !strcmp(args[1], "tune")) {
      rfid_diagnostic_expect(RFID_OPERATION_TUNE);
    } else {
      assert(!strcmp(args[1], "prepare") || !strcmp(args[1], "catalog") ||
             !strcmp(args[1], "raw_list") || !strcmp(args[1], "raw_analyze") ||
             !strcmp(args[1], "raw_rename") || !strcmp(args[1], "raw_delete") ||
             !strcmp(args[1], "file_info") || !strcmp(args[1], "search") ||
             !strcmp(args[1], "mkdir") || !strcmp(args[1], "move") ||
             !strcmp(args[1], "favorites") || !strcmp(args[1], "pin") ||
             !strcmp(args[1], "unpin") || !strcmp(args[1], "fav_up") ||
             !strcmp(args[1], "fav_down") || !strcmp(args[1], "raw_locate") ||
             !strcmp(args[1], "timer") || !strcmp(args[1], "locate") ||
             !strcmp(args[1], "name") || !strcmp(args[1], "info") || !strcmp(args[1], "layout") ||
             !strcmp(args[1], "job") || !strcmp(args[1], "files") || !strcmp(args[1], "load") ||
             !strcmp(args[1], "browse") || !strcmp(args[1], "rename") || !strcmp(args[1], "folder"));
    }
    bool is_job = !strcmp(args[1], "job");
    if (s_test_outputs && !is_job) {
      expect_failed_job = prepare_output_check(!strcmp(args[1], "detect") ? RFID_OPERATION_FIELD
                                                                         : RFID_OPERATION_TUNE);
    }
    assert(cmd_rfid_native_run((int)count, args) == (is_job && expect_failed_job));
    assert(!s_storage && !s_power && !rfid_service_is_active());
  }
  assert(feof(stdin) && !ferror(stdin) && fflush(stdout) == 0);
}

int storage_mkdir_recursive(const char *path) {
  assert(s_storage && !strcmp(path, "./rfid"));
  return mkdir(path, 0700) == 0 || errno == EEXIST ? ESP_OK : ESP_FAIL;
}

#endif

#ifdef RFID_TEST_FATFS
// File scenarios must never reach a radio path.
void rf_frontend_begin_lf_shutdown(void) { abort(); }
int rf_frontend_reserve(int mode) { (void)mode;abort(); }
int rf_frontend_unreserve(int mode) { (void)mode;abort(); }
int lf_rfid_init(void) { abort(); }
int lf_rfid_check_idle_outputs(lf_rfid_idle_levels_t *levels) { (void)levels;abort(); }
int lf_rfid_measure(uint32_t ms, lf_rfid_field_report_t *out) { (void)ms;(void)out;abort(); }
int lf_rfid_listen_external(uint32_t ms, lf_rfid_field_report_t *out) { (void)ms;(void)out;abort(); }
int lf_rfid_field_start(uint32_t hz, uint16_t duty) { (void)hz;(void)duty;abort(); }
int lf_rfid_field_pause(void) { abort(); }
int lf_rfid_field_resume(uint32_t hz, uint16_t duty) { (void)hz;(void)duty;abort(); }
int lf_rfid_field_stop_checked(void) { abort(); }
int lf_rfid_rmt_open(lf_rfid_rmt_mode_t mode) { (void)mode;abort(); }
int lf_rfid_rmt_close(void) { abort(); }
int lf_rfid_rmt_receive_start(void) { abort(); }
int lf_rfid_rmt_receive_read(lf_rfid_rmt_pulse_t *p, size_t cap, size_t *n, bool *end) {
  (void)p;(void)cap;(void)n;(void)end;abort();
}
int lf_rfid_rmt_transmit(const lf_rfid_rmt_pulse_t *p, size_t count) {
  (void)p;(void)count;abort();
}
int lf_rfid_rmt_transmit_status(bool *done) { (void)done;abort(); }
#endif
int main(int argc, char **argv) {
#ifdef RFID_TEST_FATFS
  assert(argc == 3 && !strcmp(RFID_FILE_DIRECTORY, "0:/rfid"));
  rfid_fatfs_start(argv[1], argv[2]);
#else
  assert(!strcmp(RFID_FILE_DIRECTORY, "./rfid"));
  s_hold_pin = argc == 3 && !strcmp(argv[2], "--hold-pin");
  s_hold_signal = argc == 3 && !strcmp(argv[2], "--hold-signal");
  if (argc == 2 + s_hold_pin + s_hold_signal && (!strcmp(argv[1], "--signed-usb") ||
                                 !strcmp(argv[1], "--signed-ble"))) {
    rfid_session_run(!strcmp(argv[1], "--signed-ble"));
    assert(!rfid_service_is_active() && !s_storage && !s_power);
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "--interrupt")) {
    s_live = s_diagnostics = true;
    console_interrupt();
    return 0;
  }
  s_shutdown_test = argc == 2 && !strcmp(argv[1], "--shutdown");
  bool raw_live = argc == 2 && !strcmp(argv[1], "--raw-live");
  uint32_t raw_ticket = 0;
  s_live = raw_live || s_shutdown_test || (argc == 2 && !strcmp(argv[1], "--live"));
  s_test_outputs = argc >= 2 && !strcmp(argv[1], "--outputs");
  s_diagnostics = s_live || s_test_outputs || (argc >= 2 && !strcmp(argv[1], "--diagnostics"));
  if (argc == 2 + s_diagnostics && !strcmp(argv[argc - 1], "--console")) {
    console_reports();
    return 0;
  }
  assert(argc == 1 + s_diagnostics);
#endif
  uint8_t header[4], payload[12+3*(RFID_FILE_NAME_SIZE-1)], out[1024];
  for (;;) {
    size_t got = fread(header, 1, sizeof(header), stdin);
    if (!got && feof(stdin)) break;
    assert(got == sizeof(header));
    uint16_t size = header[2] | ((uint16_t)header[3] << 8);
    assert(size <= sizeof(payload) && fread(payload, 1, size, stdin) == size);
    host_rf_request_t request = {.command = SPI_CMD(header[0], header[1]), .length = size,
                                 .payload = payload, .out = out, .capacity = sizeof(out)};
#ifdef RFID_TEST_FATFS
    if (header[0] == SPI_CAT_SYSTEM) {
      assert(request.command == SPI_ID_FILE_LIST || request.command == SPI_ID_FILE_STAT);
      size_t offset = request.command == SPI_ID_FILE_LIST ? 5U : 0;
      assert(size > offset + 7 && !memcmp(payload + offset, "/sdcard/", 8));
      memcpy(payload + offset, "0:", 2);
      memmove(payload + offset + 2, payload + offset + 7, size - offset - 7);
      request.length = size - 5U;
    } else
#endif
    assert(header[0] == SPI_CAT_RFID);
    if (request.command == SPI_ID_RFID_START) {
      assert(size >= 12);
#ifndef RFID_TEST_FATFS
      if (raw_live) {
        assert(rfid_service_is_raw(payload[1]));
      } else if (s_diagnostics) {
        if (s_live) assert(payload[1] == (s_shutdown_test ? RFID_OPERATION_FIELD : RFID_OPERATION_TUNE));
        if (s_test_outputs) prepare_output_check(payload[1]);
        if (!s_shutdown_latched) rfid_diagnostic_expect(payload[1]);
      } else
#endif
      {
        assert((payload[1] >= RFID_OPERATION_SAVE && payload[1] <= RFID_OPERATION_INFO) ||
               payload[1] == RFID_OPERATION_LAYOUT || payload[1] == RFID_OPERATION_PREPARE ||
               payload[1] == RFID_OPERATION_LOCATE || payload[1] == RFID_OPERATION_FILE_INFO ||
               payload[1] == RFID_OPERATION_SEARCH || rfid_service_is_raw(payload[1]) ||
               payload[1] == RFID_OPERATION_FAVORITES || rfid_service_is_organization(payload[1]));
      }
    }
#ifndef RFID_TEST_FATFS
    rfid_transport_check(payload, size, false);
#endif
    uint8_t status;
#ifdef RFID_TEST_FATFS
    if (header[0] == SPI_CAT_SYSTEM) {
      uint16_t bytes = 0;
      status = host_files_handle(request.command, payload, request.length, out, sizeof(out), &bytes);
      request.out_length = bytes;
    } else
#endif
    {
      status = host_rfid_handle(&request);
    }
#ifdef RFID_TEST_FATFS
    if (request.command == SPI_ID_RFID_START) {
      assert(!s_storage && !s_power && !rfid_service_is_active());
      rfid_fatfs_remount();
    }
#endif
    assert(request.out_length <= sizeof(out));
#ifndef RFID_TEST_FATFS
    if (s_shutdown_latched && request.command == SPI_ID_RFID_START) {
      assert(status == SPI_STATUS_BUSY && !request.out_length && !s_power && !s_joinable);
    }
    if (s_live && status == SPI_STATUS_OK) {
      if (request.command == SPI_ID_RFID_START) {
        advance_to(2);
        if (raw_live) {
          assert(s_storage && request.out_length == sizeof(raw_ticket));
          raw_ticket = (uint32_t)out[0] | ((uint32_t)out[1] << 8) |
                       ((uint32_t)out[2] << 16) | ((uint32_t)out[3] << 24);
        }
      }
      if (s_shutdown_test && !s_shutdown_latched && request.command == SPI_ID_RFID_POLL) {
        assert(rfid_service_shutdown() == ESP_ERR_NOT_FINISHED);
        assert(rfid_service_is_active() && s_power);
        release_worker();
        rfid_diagnostic_inject_high(2);
        assert(rfid_service_shutdown() == LF_RFID_ERR_OUTPUT_HIGH);
        rfid_diagnostic_inject_high(11);
        assert(rfid_service_shutdown() == LF_RFID_ERR_OUTPUT_HIGH);
        assert(!rfid_service_is_active() && !s_power && !s_joinable);
        rfid_diagnostic_inject_high(0);
        assert(rfid_service_shutdown() == ESP_OK);
        s_shutdown_latched = true;
      }
      if (request.command == SPI_ID_RFID_ADJUST) s_resume_window = 3;
      if (request.command == SPI_ID_RFID_POLL && s_resume_window) {
        advance_to(s_resume_window);
        s_resume_window = s_resume_window == 3 ? 4 : 0;
      }
      if (request.command == SPI_ID_RFID_STOP) release_worker();
    }
    rfid_transport_check(out, request.out_length, true);
#endif
    printf("%02x", status);
    for (unsigned i = 0; i < request.out_length; ++i) printf("%02x", out[i]);
    assert(putchar('\n') != EOF && fflush(stdout) == 0);
  }
  host_rfid_disconnect();
#ifdef RFID_TEST_FATFS
  rfid_fatfs_finish();
#else
  release_worker();
  if (raw_live) {
    rfid_service_snapshot_t snapshot;
    assert(raw_ticket && rfid_service_status(raw_ticket, &snapshot) == ESP_ERR_NOT_FOUND);
  }
#endif
  assert(!rfid_service_is_active() && !s_power && !s_storage);
  return 0;
}
