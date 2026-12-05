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

#include "uhf_service.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uhf_power_types.inc"

#define TEST_DEFAULT_MA 500U
#define TEST_ALTERNATE_MA 750U
#define TEST_BENCH_MA 1200U
#define TEST_BENCH_HIGH_MA 1400U
#define TEST_POWER_ONLY_FLAG 0x10000U
#define TEST_BENCH_FLAG 0x20000U
#define TEST_HANDLE 42

static int s_open_read_error = ESP_ERR_NVS_NOT_FOUND;
static int s_open_write_error, s_read_error, s_write_error, s_commit_error;
static int s_read_opens, s_write_opens, s_reads, s_writes, s_commits, s_closes, s_logs;
static int s_live_handles, s_tasks;
static uint16_t s_stored_ma, s_pending_ma, s_task_current_ma;
static uintptr_t s_task_argument;
static bool s_has_pending, s_mutex_failure, s_task_failure;
static _Thread_local bool s_is_locked;
static _Thread_local int s_handle_mode;
static pthread_mutex_t s_gate_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_gate_changed = PTHREAD_COND_INITIALIZER;
static enum { TEST_BLOCK_NONE, TEST_BLOCK_READ, TEST_BLOCK_COMMIT } s_block_nvs;
static bool s_gate_entered, s_gate_released;
static unsigned s_lock_attempts;
static int64_t s_clock_us = 1000000;
static uhf_state_t s_last_state;
static esp_err_t s_last_error;
static char s_last_detail[UHF_DETAIL_BYTES];
static bool s_power_only_detail;

static bool bench_task(void) { return (s_task_argument & TEST_BENCH_FLAG) != 0; }

static bool power_only_task(void) { return (s_task_argument & TEST_POWER_ONLY_FLAG) != 0; }

static void wait_at_nvs(int operation) {
  assert(pthread_mutex_lock(&s_gate_mutex) == 0);
  if ((int)s_block_nvs == operation) {
    s_gate_entered = true;
    assert(pthread_cond_broadcast(&s_gate_changed) == 0);
    while (!s_gate_released)
      assert(pthread_cond_wait(&s_gate_changed, &s_gate_mutex) == 0);
  }
  assert(pthread_mutex_unlock(&s_gate_mutex) == 0);
}

static void log_event(const char *tag, const char *format, ...) {
  assert(tag != NULL && format != NULL);
  s_logs++;
}

static const char *esp_err_to_name(esp_err_t error) {
  (void)error;
  return "mock error";
}

static SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *storage) {
  if (s_mutex_failure)
    return NULL;
  assert(pthread_mutex_init(storage, NULL) == 0);
  return storage;
}

static BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, uint32_t timeout) {
  assert(mutex != NULL && !s_is_locked);
  assert(timeout == portMAX_DELAY);
  assert(pthread_mutex_lock(&s_gate_mutex) == 0);
  s_lock_attempts++;
  assert(pthread_cond_broadcast(&s_gate_changed) == 0);
  assert(pthread_mutex_unlock(&s_gate_mutex) == 0);
  assert(pthread_mutex_lock(mutex) == 0);
  s_is_locked = true;
  return pdTRUE;
}

static void xSemaphoreGive(SemaphoreHandle_t mutex) {
  assert(s_is_locked);
  s_is_locked = false;
  assert(pthread_mutex_unlock(mutex) == 0);
}

static esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out_handle) {
  assert(s_is_locked && strcmp(name, "uhf") == 0);
  assert(mode == NVS_READONLY || mode == NVS_READWRITE);
  int error;
  if (mode == NVS_READONLY) {
    s_read_opens++;
    error = s_open_read_error;
  } else {
    s_write_opens++;
    error = s_open_write_error;
  }
  if (error != ESP_OK)
    return error;
  assert(s_live_handles++ == 0);
  s_handle_mode = mode;
  *out_handle = TEST_HANDLE;
  return ESP_OK;
}

static esp_err_t nvs_get_u16(nvs_handle_t handle, const char *key, uint16_t *out_value) {
  assert(s_is_locked && s_live_handles == 1 && handle == TEST_HANDLE);
  assert(s_handle_mode == NVS_READONLY && strcmp(key, "host_ma") == 0);
  s_reads++;
  wait_at_nvs(TEST_BLOCK_READ);
  if (s_read_error != ESP_OK)
    return s_read_error;
  *out_value = s_stored_ma;
  return ESP_OK;
}

static esp_err_t nvs_set_u16(nvs_handle_t handle, const char *key, uint16_t value) {
  assert(s_is_locked && s_live_handles == 1 && handle == TEST_HANDLE);
  assert(s_handle_mode == NVS_READWRITE && strcmp(key, "host_ma") == 0);
  s_writes++;
  if (s_write_error != ESP_OK)
    return s_write_error;
  s_pending_ma = value;
  s_has_pending = true;
  return ESP_OK;
}

static esp_err_t nvs_commit(nvs_handle_t handle) {
  assert(s_is_locked && s_live_handles == 1 && handle == TEST_HANDLE);
  assert(s_handle_mode == NVS_READWRITE && s_has_pending);
  s_commits++;
  wait_at_nvs(TEST_BLOCK_COMMIT);
  if (s_commit_error != ESP_OK)
    return s_commit_error;
  s_stored_ma = s_pending_ma;
  return ESP_OK;
}

static void nvs_close(nvs_handle_t handle) {
  assert(s_is_locked && s_live_handles == 1 && handle == TEST_HANDLE);
  s_live_handles--;
  s_closes++;
  s_has_pending = false;
}

static int64_t esp_timer_get_time(void) {
  return s_clock_us;
}

static void worker(void *arg);
static void cleanup_retry(esp_err_t (*operation)(void), const char *detail);

static void state(uhf_state_t value, esp_err_t error, const char *detail) {
  assert(detail != NULL);
  s_last_state = value;
  s_last_error = error;
  snprintf(s_last_detail, sizeof(s_last_detail), "%s", detail);
  if(strstr(detail,"power-only") && strstr(detail,"5V ON")) s_power_only_detail=true;
}

static BaseType_t xTaskCreatePinnedToCoreWithCaps(void (*entry)(void *), const char *name,
    uint32_t stack, void *arg, uint32_t priority, void *out_task, uint32_t core, uint32_t caps) {
  assert(entry == worker && strcmp(name, "uhf") == 0 && stack > 0);
  assert(out_task == NULL && priority == SYS_PRIO_SERVICE_LO);
  assert((uintptr_t)arg == TEST_DEFAULT_MA || (uintptr_t)arg == TEST_ALTERNATE_MA ||
         (uintptr_t)arg == TEST_BENCH_HIGH_MA ||
         (uintptr_t)arg == (TEST_BENCH_MA | TEST_BENCH_FLAG) ||
         (uintptr_t)arg == (TEST_BENCH_HIGH_MA | TEST_BENCH_FLAG) ||
         (uintptr_t)arg == (TEST_BENCH_HIGH_MA | TEST_POWER_ONLY_FLAG | TEST_BENCH_FLAG));
  s_task_argument=(uintptr_t)arg;
  s_task_current_ma = (uint16_t)(uintptr_t)arg;
  assert(core == SYS_CORE_RADIO && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  assert(!s_is_locked && uhf_service_running());
  s_tasks++;
  return s_task_failure ? 0 : pdPASS;
}

#include "uhf_worker_host_stubs.inc"
#define free tracked_free
#include "uhf_power_production.inc"
#undef free

static uhf_power_config_t get_power(void) {
  uhf_power_config_t config;
  memset(&config, 0xA5, sizeof(config));
  assert(uhf_service_power_get(&config) == ESP_OK);
  assert(!s_is_locked && s_live_handles == 0);
  return config;
}

static void assert_config(uint16_t selected, uint16_t session, uint16_t persisted, bool has_persisted) {
  uhf_power_config_t config = get_power();
  assert(config.selected_ma == selected && config.session_ma == session);
  assert(config.persisted_ma == persisted && config.has_persisted == has_persisted);
}

static void complete_worker(void) {
  assert(uhf_service_running());
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  atomic_store(&s_is_running, false);
  xSemaphoreGive(s_mutex);
}

static void test_load(const char *scenario) {
  uint16_t expected = TEST_DEFAULT_MA;
  bool has_persisted = false;
  if (strcmp(scenario, "missing_namespace") != 0)
    s_open_read_error = ESP_OK;
  if (strcmp(scenario, "missing_key") == 0)
    s_read_error = ESP_ERR_NVS_NOT_FOUND;
  if (strcmp(scenario, "persisted_500") == 0 || strcmp(scenario, "persisted_750") == 0 ||
      strcmp(scenario, "persisted_1400") == 0) {
    s_stored_ma = strcmp(scenario, "persisted_750") == 0 ? TEST_ALTERNATE_MA : TEST_DEFAULT_MA;
    if (strcmp(scenario, "persisted_1400") == 0) s_stored_ma = TEST_BENCH_HIGH_MA;
    expected = s_stored_ma;
    has_persisted = true;
  }
  if (strcmp(scenario, "invalid_stored") == 0)
    s_stored_ma = 1500;
  if (strcmp(scenario, "stored_bench_rejected") == 0)
    s_stored_ma = TEST_BENCH_MA;
  if (strcmp(scenario, "type_error") == 0)
    s_read_error = ESP_ERR_NVS_TYPE_MISMATCH;
  if (strcmp(scenario, "read_error") == 0)
    s_read_error = ESP_FAIL;
  if (strcmp(scenario, "open_error") == 0)
    s_open_read_error = ESP_FAIL;
  assert(uhf_service_power_get(NULL) == ESP_ERR_INVALID_ARG && s_read_opens == 0);
  assert_config(expected, 0, has_persisted ? expected : 0, has_persisted);
  assert(!get_power().bench_armed && !get_power().bench_session);
  assert(!get_power().bench_power_only && !get_power().session_power_only);
  assert_config(expected, 0, has_persisted ? expected : 0, has_persisted);
  assert(s_read_opens == 1 && s_write_opens == 0 && s_writes == 0 && s_commits == 0);
  assert(s_reads == (s_open_read_error == ESP_OK) && s_closes == s_reads);
  if (strcmp(scenario, "invalid_stored") == 0 || strcmp(scenario, "type_error") == 0 ||
      strcmp(scenario, "read_error") == 0 || strcmp(scenario, "open_error") == 0)
    assert(s_logs > 0);
}

static void test_values(void) {
  const uint16_t rejected[] = {0, 1, 499, 501, 749, 751, 1000, 1200, 1399, 1401, 1500, UINT16_MAX};
  for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
    assert(uhf_service_power_set(rejected[i], false) == ESP_ERR_INVALID_ARG);
    assert(uhf_service_power_set(rejected[i], true) == ESP_ERR_INVALID_ARG);
  }
  assert_config(TEST_DEFAULT_MA, 0, 0, false);
  assert(uhf_service_power_set(TEST_ALTERNATE_MA, false) == ESP_OK);
  assert_config(TEST_ALTERNATE_MA, 0, 0, false);
  assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_OK);
  assert_config(TEST_DEFAULT_MA, 0, 0, false);
  assert(s_write_opens == 0 && s_writes == 0 && s_commits == 0);
}

static void test_session(bool fail_task) {
  assert(uhf_service_power_set(TEST_ALTERNATE_MA, false) == ESP_OK);
  s_task_failure = fail_task;
  assert(uhf_service_start() == (fail_task ? ESP_ERR_NO_MEM : ESP_OK));
  assert_config(TEST_ALTERNATE_MA, TEST_ALTERNATE_MA, 0, false);
  assert(s_task_current_ma == TEST_ALTERNATE_MA);
  assert(s_tasks == 1 && uhf_service_running() == !fail_task);
  if (fail_task) {
    assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_OK);
    s_task_failure = false;
    assert(uhf_service_start() == ESP_OK);
    assert_config(TEST_DEFAULT_MA, TEST_DEFAULT_MA, 0, false);
    complete_worker();
    return;
  }
  assert(uhf_service_start() == ESP_ERR_INVALID_STATE && s_tasks == 1);
  assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_ERR_INVALID_STATE);
  assert(uhf_service_power_set(TEST_DEFAULT_MA, true) == ESP_ERR_INVALID_STATE);
  uhf_service_stop();
  assert(uhf_service_running() && atomic_load(&s_should_stop));
  assert(uhf_service_power_set(TEST_DEFAULT_MA, true) == ESP_ERR_INVALID_STATE);
  assert_config(TEST_ALTERNATE_MA, TEST_ALTERNATE_MA, 0, false);
  complete_worker();
  assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_OK);
  assert_config(TEST_DEFAULT_MA, TEST_ALTERNATE_MA, 0, false);
  assert(uhf_service_start() == ESP_OK);
  assert_config(TEST_DEFAULT_MA, TEST_DEFAULT_MA, 0, false);
  assert(s_task_current_ma == TEST_DEFAULT_MA);
  assert(!atomic_load(&s_should_stop) && s_tasks == 2 && s_write_opens == 0);
  complete_worker();
}

static void test_save(const char *scenario) {
  const uint16_t selected = strstr(scenario, "1400") ? TEST_BENCH_HIGH_MA : TEST_ALTERNATE_MA;
  s_open_read_error = ESP_OK;
  s_stored_ma = TEST_DEFAULT_MA;
  assert_config(TEST_DEFAULT_MA, 0, TEST_DEFAULT_MA, true);
  if (strstr(scenario, "open_failure") != NULL)
    s_open_write_error = ESP_FAIL;
  if (strstr(scenario, "write_failure") != NULL)
    s_write_error = ESP_ERR_NVS_TYPE_MISMATCH;
  if (strstr(scenario, "commit_failure") != NULL)
    s_commit_error = ESP_FAIL;
  int expected = s_open_write_error ? s_open_write_error : s_write_error ? s_write_error : s_commit_error;
  assert(uhf_service_power_set(selected, true) == expected);
  uint16_t chosen = expected == ESP_OK ? selected : TEST_DEFAULT_MA;
  assert_config(chosen, 0, chosen, true);
  assert(s_stored_ma == chosen && s_write_opens == 1 && s_live_handles == 0);
  assert(s_writes == (s_open_write_error == ESP_OK));
  assert(s_commits == (s_open_write_error == ESP_OK && s_write_error == ESP_OK));
  assert(s_closes == 1 + (s_open_write_error == ESP_OK));
  if (expected != ESP_OK) {
    s_open_write_error = s_write_error = s_commit_error = ESP_OK;
    assert(uhf_service_power_set(selected, true) == ESP_OK);
    assert_config(selected, 0, selected, true);
  }
  assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_OK);
  assert_config(TEST_DEFAULT_MA, 0, selected, true);
}

static void test_cli(void) {
  char *args[] = {"uhf", "power", "750", "save", "extra"};
  assert(power_command(2, args) == 0);
  assert_config(TEST_DEFAULT_MA, 0, 0, false);
  assert(s_write_opens == 0);
  const char *rejected[] = {"", "0", "500.0", "0750", "+750", "750mA", "750 ",
                           " 750", "500\n", "1000", "1200", "01400", "1400mA", "1400 ", "65536", "-500", "save"};
  for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
    args[2] = (char *)rejected[i];
    assert(power_command(3, args) == 1);
    assert(power_command(4, args) == 1);
    assert_config(TEST_DEFAULT_MA, 0, 0, false);
  }
  args[2] = "750";
  const char *bad_suffixes[] = {"", "SAVE", "save ", "now"};
  for (size_t i = 0; i < sizeof(bad_suffixes) / sizeof(bad_suffixes[0]); i++) {
    args[3] = (char *)bad_suffixes[i];
    assert(power_command(4, args) == 1);
  }
  args[3] = "save";
  assert(power_command(5, args) == 1);
  assert_config(TEST_DEFAULT_MA, 0, 0, false);
  assert(s_write_opens == 0);
  assert(power_command(3, args) == 0);
  assert_config(TEST_ALTERNATE_MA, 0, 0, false);
  args[2] = "500";
  assert(power_command(4, args) == 0);
  assert_config(TEST_DEFAULT_MA, 0, TEST_DEFAULT_MA, true);
  assert(uhf_service_start() == ESP_OK);
  args[2] = "750";
  assert(power_command(3, args) == 1);
  assert(power_command(4, args) == 1);
  assert_config(TEST_DEFAULT_MA, TEST_DEFAULT_MA, TEST_DEFAULT_MA, true);
  complete_worker();
  s_commit_error = ESP_FAIL;
  assert(power_command(4, args) == 1);
  assert_config(TEST_DEFAULT_MA, TEST_DEFAULT_MA, TEST_DEFAULT_MA, true);
  s_commit_error = ESP_OK;
  assert(power_command(4, args) == 0);
  assert_config(TEST_ALTERNATE_MA, TEST_DEFAULT_MA, TEST_ALTERNATE_MA, true);
}

typedef struct {
  bool start;
  esp_err_t result;
} test_operation_t;

static void *run_operation(void *arg) {
  test_operation_t *operation = arg;
  operation->result = operation->start ? uhf_service_start()
                                      : uhf_service_power_set(TEST_ALTERNATE_MA, true);
  return NULL;
}

static void test_concurrent_start(bool save_first) {
  ensure_mutex();
  if (save_first) {
    assert_config(TEST_DEFAULT_MA, 0, 0, false);
    s_block_nvs = TEST_BLOCK_COMMIT;
  } else {
    s_open_read_error = ESP_OK;
    s_stored_ma = TEST_DEFAULT_MA;
    s_block_nvs = TEST_BLOCK_READ;
  }
  pthread_t first, second;
  test_operation_t first_operation = {.start = !save_first, .result = ESP_FAIL};
  test_operation_t second_operation = {.start = save_first, .result = ESP_FAIL};
  assert(pthread_create(&first, NULL, run_operation, &first_operation) == 0);
  assert(pthread_mutex_lock(&s_gate_mutex) == 0);
  while (!s_gate_entered)
    assert(pthread_cond_wait(&s_gate_changed, &s_gate_mutex) == 0);
  unsigned attempts = s_lock_attempts;
  assert(pthread_mutex_unlock(&s_gate_mutex) == 0);
  assert(pthread_create(&second, NULL, run_operation, &second_operation) == 0);
  assert(pthread_mutex_lock(&s_gate_mutex) == 0);
  while (s_lock_attempts == attempts)
    assert(pthread_cond_wait(&s_gate_changed, &s_gate_mutex) == 0);
  s_gate_released = true;
  assert(pthread_cond_broadcast(&s_gate_changed) == 0);
  assert(pthread_mutex_unlock(&s_gate_mutex) == 0);
  assert(pthread_join(first, NULL) == 0);
  assert(pthread_join(second, NULL) == 0);
  assert(first_operation.result == ESP_OK);
  assert(second_operation.result == (save_first ? ESP_OK : ESP_ERR_INVALID_STATE));
  uint16_t chosen = save_first ? TEST_ALTERNATE_MA : TEST_DEFAULT_MA;
  assert_config(chosen, chosen, chosen, true);
  assert(s_task_current_ma == chosen && s_tasks == 1 && s_writes == (int)save_first);
  assert(s_commits == (int)save_first);
  complete_worker();
}

static void assert_bench(bool armed, bool session, uint32_t elapsed) {
  uhf_power_config_t config = get_power();
  assert(config.bench_armed == armed && config.bench_session == session);
  assert(config.bench_elapsed_ms == elapsed);
  assert(armed ? (config.bench_current_ma == TEST_BENCH_MA ||
                  config.bench_current_ma == TEST_BENCH_HIGH_MA) : config.bench_current_ma == 0);
}

static void test_worker(const char *scenario) {
  s_worker_case = scenario;
  if(physical_reconnect_case()) {
    const uint16_t current = worker_case("worker_1400_physical_reconnect") ? TEST_BENCH_HIGH_MA : TEST_ALTERNATE_MA;
    assert(uhf_service_power_set(current,false)==ESP_OK);
    assert(uhf_service_start()==ESP_OK && s_task_current_ma==current && !bench_task());
    worker((void *)s_task_argument);
    assert(!uhf_service_running() && s_deletes==1);
    assert(!s_is_powered && s_power_enables==2 && s_power_off_attempts==2);
    assert(s_host_starts==2 && s_usb_stops==2 && s_route_calls==2);
    assert(s_route==0 && s_host==0 && s_role==0 && s_phy==0 && s_awake==0 && s_allocations==0);
    assert(s_last_state==UHF_STATE_IDLE && s_last_error==ESP_OK);
    assert_config(current,current,0,false);
    assert_bench(false,false,0);
    return;
  }
  uint16_t current=worker_case("worker_1400_no_enumeration") ? TEST_BENCH_HIGH_MA : TEST_BENCH_MA;
  assert(uhf_service_bench_arm_current(current) == ESP_OK);
  assert(uhf_service_start() == ESP_OK);
  assert(s_task_current_ma == current);
  worker((void *)s_task_argument);
  assert(!uhf_service_running() && s_deletes == 1);
  assert(s_awake == 0 && s_phy == 0 && s_host == 0 && s_role == 0 && s_route == 0);
  assert(s_allocations == 0 && s_usb_stops == s_host_starts && s_stop_commands == 0 && !s_is_powered);
  assert(s_write_opens == 0 && s_writes == 0 && s_commits == 0);
  assert_config(TEST_DEFAULT_MA, current, 0, false);
  uhf_power_config_t config = get_power();
  bool before_attempt=worker_case("worker_no_attempt") || phase_case("cancel","source") ||
      phase_case("cancel","cc");
  bool before_route=before_attempt || worker_case("worker_boost_failure") ||
      phase_case("cancel","boost") || phase_case("cancel","settle") ||
      phase_case("detach","settle") ||
      phase_case("deadline","boost") || phase_case("deadline","settle");
  bool before_host=before_route || phase_case("cancel","route") ||
      phase_case("deadline","route") || worker_case("worker_route_failure") ||
      worker_case("worker_fault_delayed_route") || phase_case("detach","route");
  bool before_poll=before_host || phase_case("cancel","host") ||
      phase_case("deadline","host") || worker_case("worker_usb_failure") ||
      worker_case("worker_fault_delayed_host") || phase_case("detach","route") || phase_case("detach","host");
  assert(before_route ? s_route_calls==0 : s_route_calls>0);
  assert(s_host_starts == (int)!before_host);
  assert(before_poll ? s_usb_polls==0 : s_usb_polls>0);
  if(before_attempt) {
    assert(s_power_enables == 0 && config.bench_elapsed_ms == 0 && s_phase_event);
  } else {
    assert(s_power_enables == 1);
    int64_t actual_us = s_power_off_us - s_power_attempt_us;
    assert(config.bench_elapsed_ms == (uint32_t)(actual_us / 1000));
    if(worker_case("worker_boost_failure") || phase_case("cancel","boost")) {
      assert(actual_us == TEST_BOOST_DELAY_US);
    } else if(phase_case("deadline","boost")) {
      assert(actual_us == TEST_BENCH_DURATION_US+TEST_BOOST_DELAY_US);
    } else if(phase_case("cancel","settle") || phase_case("detach","settle")) {
      assert(actual_us >= TEST_BOOST_DELAY_US+100000 && actual_us <= TEST_BOOST_DELAY_US+150000);
      assert(s_phase_event);
    } else if(phase_case("fault","settle") || phase_case("fault","route") ||
              phase_case("fault","host") || worker_case("worker_fault_delayed_route") ||
              worker_case("worker_fault_delayed_host")) {
      assert(actual_us == TEST_BOOST_DELAY_US+TEST_SECOND_US && s_phase_event);
      assert(s_charge_reads==1 && s_first_charge_us==s_power_ready_us+TEST_SECOND_US);
    } else if (worker_case("worker_guard_boost")) {
      assert(actual_us == TEST_BOOST_DELAY_US+TEST_SECOND_US);
      assert(s_first_charge_us==s_power_ready_us+TEST_SECOND_US && s_charge_reads==1);
      assert(strstr(s_last_detail, "boost fault") && strstr(s_last_detail, "f40/00"));
      uhf_power_guard_t guard, retained;
      assert(uhf_service_guard_get(&guard) == ESP_OK && guard.sequence == s_charge_reads);
      assert(guard.reason == UHF_GUARD_BOOST && guard.boost_fault && guard.fault_latched == 0x40);
      assert(guard.fault_live == 0 && guard.battery_mv == 3944 && s_charge_reads >= 1);
      uhf_service_stop();
      assert(uhf_service_guard_get(&retained) == ESP_OK);
      assert(memcmp(&guard, &retained, sizeof(guard)) == 0);
    } else if (worker_case("worker_detach")) {
      assert(actual_us >= 2 * TEST_SECOND_US && actual_us < 3 * TEST_SECOND_US);
    } else if (worker_case("worker_blocked_poll")) {
      assert(s_power_off_us == s_host_us + TEST_BENCH_DURATION_US);
      assert(s_reader_queries == 0 && s_acquisition_steps == 0);
    } else if(phase_case("cancel","route") || phase_case("cancel","host") ||
              worker_case("worker_route_failure") || worker_case("worker_usb_failure") ||
              phase_case("detach","route") || phase_case("detach","host")) {
      assert(actual_us >= TEST_BOOST_DELAY_US+TEST_SETTLE_US && actual_us < TEST_SECOND_US);
    } else {
      assert(actual_us >= TEST_BENCH_DURATION_US && actual_us < TEST_BENCH_DURATION_US + 20000);
    }
  }
  bool error=worker_case("worker_boost_failure") || worker_case("worker_guard_boost") ||
      phase_case("fault","settle") || phase_case("fault","route") || phase_case("fault","host") ||
      worker_case("worker_fault_delayed_route") || worker_case("worker_fault_delayed_host") ||
      worker_case("worker_route_failure") || worker_case("worker_usb_failure");
  assert(s_last_state == (error ? UHF_STATE_ERROR : UHF_STATE_IDLE));
  assert(error ? s_last_error != ESP_OK : s_last_error == ESP_OK);
  if(worker_case("worker_old_cached_fault")) {
    assert(!s_phase_event && s_charge_reads>0 && s_first_charge_us==s_power_ready_us+TEST_SECOND_US);
  }
  if(!before_route) assert(s_settle_cc_checks>=7);
  if(worker_case("worker_route_retry")) assert(s_route_calls==4);
  if (worker_case("worker_reconnect"))
    assert(s_reader_queries == 2 && s_acquisition_steps > 0);
  if (worker_case("worker_cleanup_retry"))
    assert(s_power_off_attempts == 2 && s_reader_queries == 1);
  else
    assert(s_power_off_attempts == 1);
  assert(s_clock_us == s_power_off_us + s_usb_stops*TEST_TEARDOWN_DELAY_US);
  s_clock_us += 5 * TEST_SECOND_US;
  assert_bench(false, true, config.bench_elapsed_ms);
}

static void test_guard_diagnostics(void) {
  uhf_power_guard_t guard;
  assert(uhf_service_guard_get(NULL) == ESP_ERR_INVALID_ARG);
  assert(uhf_service_guard_get(&guard) == ESP_OK && guard.sequence == 0);
  const int64_t checked = 10000000;
  uint32_t sequence = 0;
  for (unsigned conditions = 0; conditions < 128; conditions++) {
    bool get_ok = !(conditions & 1);
    battery_charge_snapshot_t battery = {
      .valid = !(conditions & 2), .voltage_valid = !(conditions & 4),
      .sampled_at_us = checked - ((conditions & 8) ? 5000001 : 5000000),
      .battery_voltage_mv = (conditions & 16) ? 3499 : 3500,
      .charger = {.boost_fault = (conditions & 32) != 0, .thermal_regulation = (conditions & 64) != 0},
    };
    bool original_rejects = !get_ok || !battery.valid || !battery.voltage_valid ||
        checked - battery.sampled_at_us > 5000000 || battery.battery_voltage_mv < 3500 ||
        battery.charger.boost_fault || battery.charger.thermal_regulation;
    uhf_guard_reason_t expected;
    if (!get_ok || !battery.valid)
      expected = conditions & 8 ? UHF_GUARD_STALE : UHF_GUARD_SNAPSHOT;
    else if (!battery.voltage_valid) expected = UHF_GUARD_VOLTAGE;
    else if (conditions & 8) expected = UHF_GUARD_STALE;
    else if (conditions & 16) expected = UHF_GUARD_LOW_BATTERY;
    else if (conditions & 32) expected = UHF_GUARD_BOOST;
    else if (conditions & 64) expected = UHF_GUARD_THERMAL;
    else expected = UHF_GUARD_OK;
    assert(record_power_guard(&battery, get_ok, checked) == expected);
    assert(uhf_service_guard_get(&guard) == ESP_OK && guard.sequence == ++sequence);
    assert((guard.reason != UHF_GUARD_OK) == original_rejects);
    assert(guard.get_ok == get_ok && guard.valid == battery.valid);
    assert(guard.checked_at_us == checked && guard.sampled_at_us == battery.sampled_at_us);
    assert(guard.age_us == checked - battery.sampled_at_us);
  }
  char status[UHF_DETAIL_BYTES * 2];
  memset(status, 'B', sizeof(status)); status[sizeof(status)-1] = '\0';
  battery_charge_snapshot_t battery = {
    .valid = true, .voltage_valid = true, .voltage_from_gauge = true,
    .gauge_valid = true, .current_valid = true, .battery_voltage_mv = 3944,
    .battery_current_ma = -321, .sampled_at_us = checked - 50, .status = status,
    .charger = {.vbat_mv = 3932, .vbus_mv = 5096, .boost_current_limit_ma = 1200,
      .raw_status = 0xE2, .fault_latched = 0x40, .fault_live = 0, .fault = 0x40,
      .raw_adc_control = 0x11, .raw_power_control = 0x2A, .raw_boost_control = 0x73,
      .vbus = VBUS_STATUS_OTG, .ntc_state = BQ25896_NTC_NORMAL, .adc_valid = true,
      .boost_fault = true, .thermal_regulation = true, .vbus_good = true, .power_good = true,
      .charge_enabled = true, .otg_enabled = true, .hiz_enabled = true, .is_recovery_required = true},
  };
  assert(record_power_guard(&battery, true, checked) == UHF_GUARD_BOOST);
  memset(status, 'X', sizeof(status));
  assert(uhf_service_guard_get(&guard) == ESP_OK);
  assert(guard.battery_mv == 3944 && guard.charger_mv == 3932 && guard.vbus_mv == 5096);
  assert(guard.boost_limit_ma == 1200 && guard.current_ma == -321 && guard.current_valid);
  assert(guard.voltage_from_gauge && guard.gauge_valid && guard.adc_valid);
  assert(guard.boost_fault && guard.thermal_regulation && guard.vbus_good && guard.power_good);
  assert(guard.charge_enabled && guard.otg_enabled && guard.hiz_enabled && guard.recovery_required);
  assert(guard.raw_status == 0xE2 && guard.vbus == VBUS_STATUS_OTG && guard.ntc_state == BQ25896_NTC_NORMAL);
  assert(guard.fault_latched == 0x40 && guard.fault_live == 0 && guard.fault == 0x40);
  assert(guard.raw_adc_control == 0x11 && guard.raw_power_control == 0x2A &&
         guard.raw_boost_control == 0x73);
  assert(strlen(guard.status) == UHF_DETAIL_BYTES - 1 && guard.status[0] == 'B');
  battery = (battery_charge_snapshot_t){0};
  assert(record_power_guard(&battery, false, checked) == UHF_GUARD_SNAPSHOT);
  assert(uhf_service_guard_get(&guard) == ESP_OK && guard.status[0] == '\0');
  battery = (battery_charge_snapshot_t){.valid = true, .voltage_valid = true,
      .battery_voltage_mv = 3500, .sampled_at_us = checked + 1};
  assert(record_power_guard(&battery, true, checked) == UHF_GUARD_OK);
  assert(uhf_service_guard_get(&guard) == ESP_OK && guard.age_us == -1);
  for (int reason = UHF_GUARD_NONE; reason < UHF_GUARD_COUNT; reason++)
    assert(strcmp(uhf_service_guard_reason_name(reason), "unknown") != 0);
  assert(strcmp(uhf_service_guard_reason_name(UHF_GUARD_COUNT), "unknown") == 0);
  assert(s_charge_reads == 0 && s_power_enables == 0 && s_write_opens == 0);
  uhf_service_stop();
  uhf_power_guard_t retained;
  assert(uhf_service_guard_get(&retained) == ESP_OK && memcmp(&guard, &retained, sizeof(guard)) == 0);
  assert(uhf_service_start() == ESP_OK);
  assert(uhf_service_guard_get(&guard) == ESP_OK && guard.sequence == 0 && guard.reason == UHF_GUARD_NONE);
  assert(guard.checked_at_us == 0 && guard.fault_latched == 0 && guard.status[0] == '\0');
  complete_worker();
}

static void test_bench_session(bool fail_task, uint16_t current) {
  s_open_read_error = ESP_OK;
  s_stored_ma = TEST_ALTERNATE_MA;
  assert_config(TEST_ALTERNATE_MA, 0, TEST_ALTERNATE_MA, true);
  assert_bench(false, false, 0);
  assert((current == TEST_BENCH_MA ? uhf_service_bench_arm(true)
                                 : uhf_service_bench_arm_current(current)) == ESP_OK);
  assert_bench(true, false, 0);
  assert(get_power().bench_current_ma == current);
  s_task_failure = fail_task;
  assert(uhf_service_start() == (fail_task ? ESP_ERR_NO_MEM : ESP_OK));
  assert(s_task_current_ma == current);
  assert_config(TEST_DEFAULT_MA, current, TEST_ALTERNATE_MA, true);
  assert_bench(false, true, 0);
  if (!fail_task) {
    assert(uhf_service_bench_arm(true) == ESP_ERR_INVALID_STATE);
    assert(uhf_service_bench_arm(false) == ESP_ERR_INVALID_STATE);
    assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA) == ESP_ERR_INVALID_STATE);
    assert(uhf_service_power_set(TEST_DEFAULT_MA, false) == ESP_ERR_INVALID_STATE);
    complete_worker();
  }
  s_task_failure = false;
  assert(uhf_service_start() == ESP_OK);
  assert(s_task_current_ma == TEST_DEFAULT_MA);
  assert_config(TEST_DEFAULT_MA, TEST_DEFAULT_MA, TEST_ALTERNATE_MA, true);
  assert_bench(false, false, 0);
  complete_worker();
  assert(s_write_opens == 0 && s_writes == 0 && s_commits == 0);
}

static void test_bench_cancel(void) {
  assert(uhf_service_bench_arm(true) == ESP_OK);
  assert(uhf_service_bench_arm(false) == ESP_OK);
  assert_bench(false, false, 0);
  assert(uhf_service_bench_arm(true) == ESP_OK);
  assert(uhf_service_power_set(TEST_ALTERNATE_MA, false) == ESP_OK);
  assert_bench(false, false, 0);
  assert(uhf_service_bench_arm(true) == ESP_OK);
  assert(uhf_service_power_set(TEST_BENCH_MA, false) == ESP_ERR_INVALID_ARG);
  assert_bench(true, false, 0);
  s_open_write_error = ESP_FAIL;
  assert(uhf_service_power_set(TEST_DEFAULT_MA, true) == ESP_FAIL);
  assert_bench(true, false, 0);
  uhf_service_stop();
  assert_bench(false, false, 0);
  assert(uhf_service_start() == ESP_OK);
  assert(s_task_current_ma != TEST_BENCH_MA);
  complete_worker();
  assert(s_writes == 0 && s_commits == 0);
}

static void test_bench_values(void) {
  const uint16_t rejected[] = {0, 1, 500, 750, 1199, 1201, 1399, 1401, 1500, UINT16_MAX};
  for(size_t i=0;i<sizeof(rejected)/sizeof(rejected[0]);i++)
    assert(uhf_service_bench_arm_current(rejected[i]) == ESP_ERR_INVALID_ARG);
  assert_bench(false, false, 0);
  assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA) == ESP_OK);
  assert(get_power().bench_current_ma == TEST_BENCH_HIGH_MA);
  assert(uhf_service_bench_arm(true) == ESP_OK);
  assert(get_power().bench_current_ma == TEST_BENCH_MA);
  assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA) == ESP_OK);
  assert(uhf_service_bench_arm(false) == ESP_OK);
  assert_bench(false, false, 0);
  assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA) == ESP_OK);
  assert(uhf_service_power_set(TEST_ALTERNATE_MA, false) == ESP_OK);
  assert_bench(false, false, 0);
  assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA) == ESP_OK);
  uhf_service_stop();
  assert_bench(false, false, 0);
  assert(s_write_opens == 0 && s_writes == 0 && s_commits == 0);
}

static void test_bench_cli(uint16_t current) {
  char *args[] = {"uhf", "test1200", "cancel", "save"};
  if(current == TEST_BENCH_HIGH_MA) args[1]="test1400";
  const char *rejected[] = {"save", "", "cancel ", "CANCEL", "1200", "confirm", "now"};
  for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
    args[2] = (char *)rejected[i];
    assert(bench_command(3, args) == 1);
    assert_bench(false, false, 0);
  }
  args[2] = "cancel";
  assert(bench_command(4, args) == 1);
  assert_bench(false, false, 0);
  assert(bench_command(2, args) == 0);
  assert_bench(true, false, 0);
  assert(get_power().bench_current_ma == current);
  assert(bench_command(3, args) == 0);
  assert_bench(false, false, 0);
  assert(bench_command(2, args) == 0);
  assert(uhf_service_start() == ESP_OK);
  assert(s_task_current_ma == current);
  assert(bench_command(2, args) == 1);
  assert(bench_command(3, args) == 1);
  assert_bench(false, true, 0);
  complete_worker();
  assert(s_write_opens == 0 && s_writes == 0 && s_commits == 0);
}

static void test_normal_1400(const char *scenario) {
  char *args[]={"uhf","power","1400","save"};
  assert(uhf_service_bench_arm(true)==ESP_OK);
  assert(power_command(3,args)==0);
  assert_config(TEST_BENCH_HIGH_MA,0,0,false);
  assert_bench(false,false,0);
  assert(s_write_opens==0);
  if(strcmp(scenario,"normal_1400_cli")==0) {
    assert(power_command(4,args)==0);
    assert_config(TEST_BENCH_HIGH_MA,0,TEST_BENCH_HIGH_MA,true);
  }
  assert(uhf_service_start()==ESP_OK);
  assert(s_task_argument==TEST_BENCH_HIGH_MA && !bench_task() && !power_only_task());
  assert(uhf_service_power_set(TEST_DEFAULT_MA,true)==ESP_ERR_INVALID_STATE);
  if(strcmp(scenario,"normal_1400_cli")==0) { complete_worker(); return; }
  bool fault=strcmp(scenario,"normal_1400_guard")==0;
  s_worker_case=fault ? "worker_guard_boost" : "worker_normal_1400";
  worker((void *)s_task_argument);
  assert(!uhf_service_running() && !s_is_powered && s_deletes==1);
  assert(s_power_enables==1 && s_power_off_attempts==1);
  assert(s_usb_stops==1 && s_host_starts==1);
  assert(s_route==0 && s_host==0 && s_role==0 && s_phy==0 && s_awake==0 && s_allocations==0);
  assert(s_last_state==(fault ? UHF_STATE_ERROR : UHF_STATE_IDLE));
  assert(fault ? s_last_error!=ESP_OK : s_last_error==ESP_OK);
  assert(s_power_off_us-s_power_attempt_us==(fault ? TEST_BOOST_DELAY_US+TEST_SECOND_US : 12005000));
  assert_config(TEST_BENCH_HIGH_MA,TEST_BENCH_HIGH_MA,0,false);
  assert_bench(false,false,0);
  assert(s_write_opens==0 && s_writes==0 && s_commits==0);
}

static void test_power_only_session(bool task_failure) {
  s_open_read_error=ESP_OK;s_stored_ma=TEST_ALTERNATE_MA;
  assert(uhf_service_power_only_arm(true)==ESP_OK);
  uhf_power_config_t config=get_power();
  assert(config.bench_power_only && !config.session_power_only && config.bench_current_ma==TEST_BENCH_HIGH_MA);
  assert_bench(true,false,0);
  s_task_failure=task_failure;
  assert(uhf_service_start()==(task_failure ? ESP_ERR_NO_MEM : ESP_OK));
  assert(s_task_argument==(TEST_POWER_ONLY_FLAG | TEST_BENCH_FLAG | TEST_BENCH_HIGH_MA));
  config=get_power();
  assert(!config.bench_power_only && config.session_power_only);
  assert_config(TEST_DEFAULT_MA,TEST_BENCH_HIGH_MA,TEST_ALTERNATE_MA,true);
  assert_bench(false,true,0);
  if(!task_failure) {
    assert(uhf_service_power_only_arm(true)==ESP_ERR_INVALID_STATE);
    assert(uhf_service_power_only_arm(false)==ESP_ERR_INVALID_STATE);
    assert(uhf_service_bench_arm_current(TEST_BENCH_MA)==ESP_ERR_INVALID_STATE);
    complete_worker();
  }
  s_task_failure=false;
  assert(uhf_service_start()==ESP_OK && s_task_argument==TEST_DEFAULT_MA);
  assert(!get_power().session_power_only && !get_power().bench_power_only);
  complete_worker();
  assert(s_write_opens==0 && s_writes==0 && s_commits==0);
}

static void test_power_only_cancel(void) {
  for(unsigned action=0;action<6;action++) {
    assert(uhf_service_power_only_arm(true)==ESP_OK && get_power().bench_power_only);
    if(action==0) assert(uhf_service_power_only_arm(false)==ESP_OK);
    if(action==1) assert(uhf_service_bench_arm(true)==ESP_OK);
    if(action==2) assert(uhf_service_bench_arm_current(TEST_BENCH_HIGH_MA)==ESP_OK);
    if(action==3) assert(uhf_service_bench_arm(false)==ESP_OK);
    if(action==4) assert(uhf_service_power_set(TEST_ALTERNATE_MA,false)==ESP_OK);
    if(action==5) uhf_service_stop();
    assert(!get_power().bench_power_only && !get_power().session_power_only);
    assert(get_power().bench_armed==(action==1 || action==2));
  }
  assert(uhf_service_power_only_arm(true)==ESP_OK);
  s_open_write_error=ESP_FAIL;
  assert(uhf_service_power_set(TEST_DEFAULT_MA,true)==ESP_FAIL && get_power().bench_power_only);
  assert(s_writes==0 && s_commits==0);
}

static void test_power_only_cli(void) {
  char *args[]={"uhf","poweronly","cancel","save"};
  const char *rejected[]={"save","1400","1200","","CANCEL","cancel ","now"};
  for(size_t i=0;i<sizeof(rejected)/sizeof(rejected[0]);i++) {
    args[2]=(char *)rejected[i];
    assert(bench_command(3,args)==1 && !get_power().bench_power_only);
  }
  args[2]="cancel";
  assert(bench_command(4,args)==1 && !get_power().bench_power_only);
  assert(bench_command(2,args)==0 && get_power().bench_power_only);
  assert(bench_command(3,args)==0 && !get_power().bench_power_only);
  assert(bench_command(2,args)==0);
  assert(uhf_service_start()==ESP_OK && power_only_task());
  assert(bench_command(2,args)==1 && bench_command(3,args)==1);
  complete_worker();
  assert(s_write_opens==0 && s_writes==0 && s_commits==0);
}

static void test_power_only_worker(const char *scenario) {
  s_worker_case=scenario+strlen("poweronly_");
  assert(uhf_service_power_only_arm(true)==ESP_OK);
  assert(uhf_service_start()==ESP_OK && power_only_task());
  worker((void *)s_task_argument);
  assert(!uhf_service_running() && s_deletes==1 && !s_is_powered);
  assert(s_awake==0 && s_phy==0 && s_role==0 && s_allocations==0);
  assert(s_route==0 && s_host==0 && s_route_calls==0 && s_host_starts==0);
  assert(s_usb_polls==0 && s_usb_stops==0 && s_reader_queries==0 && s_stop_commands==0);
  assert(s_acquisition_steps==0 && s_write_opens==0 && s_writes==0 && s_commits==0);
  uhf_power_config_t config=get_power();
  assert_config(TEST_DEFAULT_MA,TEST_BENCH_HIGH_MA,0,false);
  assert(config.session_power_only && !config.bench_power_only);
  if(worker_case("worker_no_attempt")) {
    assert(s_power_enables==0 && config.bench_elapsed_ms==0 && !s_power_only_detail);
  } else {
    assert(s_power_enables==1);
    int64_t actual_us=s_power_off_us-s_power_attempt_us;
    assert(config.bench_elapsed_ms==(uint32_t)(actual_us/1000));
    if(worker_case("worker_boost_failure")) assert(actual_us==TEST_BOOST_DELAY_US);
    else {
      assert(s_power_only_detail);
      if(worker_case("worker_cancel_settle")) assert(actual_us>=135000 && actual_us<=185000);
      else if(worker_case("worker_detach")) assert(actual_us>=2*TEST_SECOND_US && actual_us<3*TEST_SECOND_US);
      else if(worker_case("worker_guard_boost")) {
        assert(actual_us==TEST_BOOST_DELAY_US+TEST_SECOND_US && s_charge_reads==1);
        assert(strstr(s_last_detail,"boost fault") && strstr(s_last_detail,"f40/00"));
      } else if(worker_case("worker_deadline_boost")) assert(actual_us==TEST_BENCH_DURATION_US+TEST_BOOST_DELAY_US);
      else assert(actual_us>=TEST_BENCH_DURATION_US && actual_us<TEST_BENCH_DURATION_US+20000);
    }
  }
  bool error=worker_case("worker_boost_failure") || worker_case("worker_guard_boost");
  assert(s_last_state==(error ? UHF_STATE_ERROR : UHF_STATE_IDLE));
  assert(error ? s_last_error!=ESP_OK : s_last_error==ESP_OK);
  assert(s_power_off_attempts==(worker_case("worker_cleanup_retry") ? 2 : 1));
  assert(s_clock_us==s_power_off_us);
  assert_bench(false,true,config.bench_elapsed_ms);
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const char *scenario = argv[1];
  if(strncmp(scenario,"normal_1400_",12)==0)
    test_normal_1400(scenario);
  else if(strncmp(scenario,"poweronly_worker_",17)==0)
    test_power_only_worker(scenario);
  else if(strcmp(scenario,"poweronly_session")==0 || strcmp(scenario,"poweronly_task_failure")==0)
    test_power_only_session(strcmp(scenario,"poweronly_task_failure")==0);
  else if(strcmp(scenario,"poweronly_cancel")==0)
    test_power_only_cancel();
  else if(strcmp(scenario,"poweronly_cli")==0)
    test_power_only_cli();
  else if (strcmp(scenario, "values") == 0)
    test_values();
  else if (strcmp(scenario, "guard_diagnostics") == 0)
    test_guard_diagnostics();
  else if (strcmp(scenario, "bench_session") == 0 || strcmp(scenario, "bench_task_failure") == 0)
    test_bench_session(strcmp(scenario, "bench_task_failure") == 0, TEST_BENCH_MA);
  else if (strcmp(scenario, "bench_1400_session") == 0 || strcmp(scenario, "bench_1400_task_failure") == 0)
    test_bench_session(strcmp(scenario, "bench_1400_task_failure") == 0, TEST_BENCH_HIGH_MA);
  else if (strcmp(scenario, "bench_values") == 0)
    test_bench_values();
  else if (strcmp(scenario, "bench_cancel") == 0)
    test_bench_cancel();
  else if (strcmp(scenario, "bench_cli") == 0)
    test_bench_cli(TEST_BENCH_MA);
  else if (strcmp(scenario, "bench_1400_cli") == 0)
    test_bench_cli(TEST_BENCH_HIGH_MA);
  else if (strncmp(scenario, "worker_", 7) == 0)
    test_worker(scenario);
  else if (strcmp(scenario, "cli") == 0)
    test_cli();
  else if (strcmp(scenario, "save_before_start") == 0 || strcmp(scenario, "start_before_save") == 0)
    test_concurrent_start(strcmp(scenario, "save_before_start") == 0);
  else if (strcmp(scenario, "session") == 0 || strcmp(scenario, "task_failure") == 0)
    test_session(strcmp(scenario, "task_failure") == 0);
  else if (strncmp(scenario, "save", 4) == 0)
    test_save(scenario);
  else if (strcmp(scenario, "mutex_failure") == 0) {
    uhf_power_config_t config;
    s_mutex_failure = true;
    assert(uhf_service_power_get(&config) != ESP_OK);
    assert(uhf_service_power_set(TEST_ALTERNATE_MA, true) != ESP_OK);
    assert(uhf_service_start() == ESP_ERR_NO_MEM && !uhf_service_running());
    assert(s_read_opens == 0 && s_write_opens == 0);
  } else
    test_load(scenario);
  assert(!s_is_locked && s_live_handles == 0);
  return 0;
}
