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
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define TEST_CATEGORY 0x80
#define TEST_COMMAND 0x8002
#define TEST_THREADS 16
#define TEST_OUTPUT_BYTES 8

static atomic_uint s_created, s_deleted, s_alloc_failures, s_calls, s_finished;
static pthread_mutex_t s_gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_gate_condition = PTHREAD_COND_INITIALIZER;
static unsigned s_ready, s_entered;
static bool s_go, s_release;
static uint16_t s_seen_capacity;
static esp_err_t s_self_result, s_parent_result;

SemaphoreHandle_t xSemaphoreCreateMutex(void) {
  unsigned failures = atomic_load(&s_alloc_failures);
  if (failures != 0 && atomic_compare_exchange_strong(&s_alloc_failures, &failures, failures - 1))
    return NULL;
  SemaphoreHandle_t mutex = malloc(sizeof(*mutex));
  assert(mutex != NULL && pthread_mutex_init(mutex, NULL) == 0);
  atomic_fetch_add(&s_created, 1);
  return mutex;
}

void vSemaphoreDelete(SemaphoreHandle_t mutex) {
  assert(pthread_mutex_destroy(mutex) == 0);
  free(mutex);
  atomic_fetch_add(&s_deleted, 1);
}

void vTaskDelay(unsigned ticks) {
  assert(ticks > 0);
  struct timespec delay = {.tv_nsec = 1000000};
  nanosleep(&delay, NULL);
}

static uint8_t basic(uint16_t command, const uint8_t *payload, uint16_t length,
                     uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  atomic_fetch_add(&s_calls, 1);
  s_seen_capacity = capacity;
  if (capacity > 0) {
    out[0] = 0xA5;
    *out_length = 1;
  }
  return SPI_STATUS_OK;
}

static host_link_handler_t make_handler(uint8_t category, uint8_t minimum, uint8_t maximum) {
  return (host_link_handler_t){.category = category, .op_min = minimum, .op_max = maximum,
                               .out_cap = TEST_OUTPUT_BYTES, .handle = basic, .name = "test"};
}

static host_link_dispatch_request_t make_request(uint16_t command, uint8_t *out) {
  return (host_link_dispatch_request_t){.command = command, .out = out,
                                        .capacity = TEST_OUTPUT_BYTES};
}

static void *register_worker(void *arg) {
  pthread_mutex_lock(&s_gate_lock);
  s_ready++;
  pthread_cond_broadcast(&s_gate_condition);
  while (!s_go)
    pthread_cond_wait(&s_gate_condition, &s_gate_lock);
  pthread_mutex_unlock(&s_gate_lock);
  host_link_handler_t handler = make_handler((uint8_t)(uintptr_t)arg, 1, 3);
  assert(host_link_register(&handler) == ESP_OK);
  return NULL;
}

static void initialization_and_ranges(void) {
  host_link_handler_t handler = make_handler(TEST_CATEGORY, 1, 3);
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_ERR_NOT_FOUND);
  atomic_store(&s_alloc_failures, 1);
  assert(host_link_register(&handler) == ESP_ERR_NO_MEM);
  pthread_t threads[TEST_THREADS];
  for (uintptr_t i = 0; i < TEST_THREADS; i++)
    assert(pthread_create(&threads[i], NULL, register_worker, (void *)(i + 1)) == 0);
  pthread_mutex_lock(&s_gate_lock);
  while (s_ready != TEST_THREADS)
    pthread_cond_wait(&s_gate_condition, &s_gate_lock);
  s_go = true;
  pthread_cond_broadcast(&s_gate_condition);
  pthread_mutex_unlock(&s_gate_lock);
  for (unsigned i = 0; i < TEST_THREADS; i++)
    assert(pthread_join(threads[i], NULL) == 0);
  assert(atomic_load(&s_created) - atomic_load(&s_deleted) == 1);
  for (uint8_t i = 1; i <= TEST_THREADS; i++)
    assert(host_link_unregister(i, 1) == ESP_OK);
  assert(host_link_register(NULL) == ESP_ERR_INVALID_ARG);
  handler.handle = NULL;
  assert(host_link_register(&handler) == ESP_ERR_INVALID_ARG);
  handler.handle = basic;
  handler.out_cap = HOST_FILE_CHUNK + 1;
  assert(host_link_register(&handler) == ESP_ERR_INVALID_ARG);
  handler.out_cap = TEST_OUTPUT_BYTES;
  handler.op_min = 4;
  assert(host_link_register(&handler) == ESP_ERR_INVALID_ARG);
  handler.op_min = 1;
  assert(host_link_register(&handler) == ESP_OK);
  assert(host_link_register(&handler) == ESP_ERR_INVALID_STATE);
  handler.op_min = 2;
  handler.op_max = 4;
  assert(host_link_register(&handler) == ESP_ERR_INVALID_STATE);
  handler.op_min = 0;
  handler.op_max = 2;
  assert(host_link_register(&handler) == ESP_ERR_INVALID_STATE);
  handler.op_min = 4;
  handler.op_max = 4;
  assert(host_link_register(&handler) == ESP_OK);
  assert(host_link_unregister(TEST_CATEGORY, 4) == ESP_OK);
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
  for (uint8_t i = 0; i < HOST_LINK_MAX_HANDLERS; i++) {
    handler = make_handler(i, 0, 0);
    assert(host_link_register(&handler) == ESP_OK);
  }
  handler = make_handler(TEST_CATEGORY, 0, 0);
  assert(host_link_register(&handler) == ESP_ERR_NO_MEM);
  for (uint8_t i = 0; i < HOST_LINK_MAX_HANDLERS; i++)
    assert(host_link_unregister(i, 0) == ESP_OK);
}

static uint8_t oversized(uint16_t command, const uint8_t *payload, uint16_t length,
                         uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  (void)out;
  *out_length = capacity + 1;
  return SPI_STATUS_OK;
}

static void bounded_responses(void) {
  host_link_handler_t handler = make_handler(TEST_CATEGORY, 1, 3);
  assert(host_link_register(&handler) == ESP_OK);
  uint8_t output[TEST_OUTPUT_BYTES + 2] = {0};
  output[0] = 0xC3;
  output[TEST_OUTPUT_BYTES + 1] = 0x5C;
  host_link_dispatch_request_t request = make_request(TEST_COMMAND, output + 1);
  request.capacity = 2;
  assert(host_link_dispatch_invoke(&request));
  assert(request.status == SPI_STATUS_OK && request.out_length == 1 && s_seen_capacity == 2);
  assert(output[0] == 0xC3 && output[1] == 0xA5 && output[TEST_OUTPUT_BYTES + 1] == 0x5C);
  request.capacity = TEST_OUTPUT_BYTES + 1;
  assert(host_link_dispatch_invoke(&request) && s_seen_capacity == TEST_OUTPUT_BYTES);
  unsigned calls = atomic_load(&s_calls);
  request.out = NULL;
  assert(host_link_dispatch_invoke(&request) && request.status == SPI_STATUS_INVALID_ARG);
  request.capacity = 0;
  request.length = 1;
  assert(host_link_dispatch_invoke(&request) && request.status == SPI_STATUS_INVALID_ARG);
  assert(atomic_load(&s_calls) == calls);
  request.length = 0;
  assert(host_link_dispatch_invoke(&request) && request.status == SPI_STATUS_OK);
  request.command = 0xFF00;
  assert(!host_link_dispatch_invoke(&request));
  assert(!host_link_dispatch_invoke(NULL));
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
  handler.handle = oversized;
  assert(host_link_register(&handler) == ESP_OK);
  request = make_request(TEST_COMMAND, output + 1);
  assert(host_link_dispatch_invoke(&request));
  assert(request.status == SPI_STATUS_ERROR && request.out_length == 0);
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
}

static uint8_t blocked(uint16_t command, const uint8_t *payload, uint16_t length,
                      uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  assert(out != NULL && capacity == TEST_OUTPUT_BYTES);
  pthread_mutex_lock(&s_gate_lock);
  s_entered++;
  pthread_cond_broadcast(&s_gate_condition);
  while (!s_release)
    pthread_cond_wait(&s_gate_condition, &s_gate_lock);
  pthread_mutex_unlock(&s_gate_lock);
  out[0] = 0x5A;
  *out_length = 1;
  return SPI_STATUS_OK;
}

static void *invoke_worker(void *arg) {
  (void)arg;
  uint8_t output[TEST_OUTPUT_BYTES];
  host_link_dispatch_request_t request = make_request(TEST_COMMAND, output);
  assert(host_link_dispatch_invoke(&request));
  assert(request.status == SPI_STATUS_OK && request.out_length == 1 && output[0] == 0x5A);
  return NULL;
}

static void *unregister_worker(void *arg) {
  (void)arg;
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
  atomic_fetch_add(&s_finished, 1);
  return NULL;
}

static void retirement_race(void) {
  host_link_handler_t handler = make_handler(TEST_CATEGORY, 1, 3);
  handler.handle = blocked;
  assert(host_link_register(&handler) == ESP_OK);
  pthread_t invokers[2], removers[2];
  for (unsigned i = 0; i < 2; i++)
    assert(pthread_create(&invokers[i], NULL, invoke_worker, NULL) == 0);
  pthread_mutex_lock(&s_gate_lock);
  while (s_entered != 2)
    pthread_cond_wait(&s_gate_condition, &s_gate_lock);
  pthread_mutex_unlock(&s_gate_lock);
  for (unsigned i = 0; i < 2; i++)
    assert(pthread_create(&removers[i], NULL, unregister_worker, NULL) == 0);
  bool retiring = false;
  for (unsigned attempt = 0; attempt < 1000 && !retiring; attempt++) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (unsigned i = 0; i < HOST_LINK_MAX_HANDLERS; i++)
      if (s_slots[i].is_used && s_slots[i].handler.category == TEST_CATEGORY)
        retiring = s_slots[i].is_retiring && s_slots[i].waiters == 2;
    xSemaphoreGive(s_lock);
    if (!retiring)
      vTaskDelay(1);
  }
  assert(retiring && atomic_load(&s_finished) == 0);
  uint8_t output[TEST_OUTPUT_BYTES];
  host_link_dispatch_request_t request = make_request(TEST_COMMAND, output);
  assert(!host_link_dispatch_invoke(&request));
  assert(host_link_register(&handler) == ESP_ERR_INVALID_STATE);
  host_link_handler_t unrelated = make_handler(TEST_CATEGORY + 1, 1, 3);
  assert(host_link_register(&unrelated) == ESP_OK);
  request.command = ((TEST_CATEGORY + 1) << 8) | 2;
  assert(host_link_dispatch_invoke(&request) && request.status == SPI_STATUS_OK);
  assert(host_link_unregister(TEST_CATEGORY + 1, 1) == ESP_OK);
  pthread_mutex_lock(&s_gate_lock);
  s_release = true;
  pthread_cond_broadcast(&s_gate_condition);
  pthread_mutex_unlock(&s_gate_lock);
  for (unsigned i = 0; i < 2; i++) {
    assert(pthread_join(invokers[i], NULL) == 0);
    assert(pthread_join(removers[i], NULL) == 0);
  }
  assert(atomic_load(&s_finished) == 2);
  request.command = TEST_COMMAND;
  assert(!host_link_dispatch_invoke(&request));
  handler.handle = basic;
  assert(host_link_register(&handler) == ESP_OK);
  assert(host_link_dispatch_invoke(&request));
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
}

static uint8_t nested(uint16_t command, const uint8_t *payload, uint16_t length,
                     uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  (void)out;
  (void)capacity;
  (void)out_length;
  s_parent_result = host_link_unregister(TEST_CATEGORY, 1);
  return SPI_STATUS_OK;
}

static uint8_t self_removal(uint16_t command, const uint8_t *payload, uint16_t length,
                           uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  (void)capacity;
  (void)out_length;
  s_self_result = host_link_unregister(TEST_CATEGORY, 1);
  host_link_dispatch_request_t request = make_request(((TEST_CATEGORY + 1) << 8) | 2, out);
  assert(host_link_dispatch_invoke(&request));
  assert(host_link_unregister(TEST_CATEGORY + 1, 1) == ESP_OK);
  return SPI_STATUS_OK;
}

static void recursive_removal(void) {
  host_link_handler_t handler = make_handler(TEST_CATEGORY, 1, 3);
  handler.handle = self_removal;
  assert(host_link_register(&handler) == ESP_OK);
  handler.category++;
  handler.handle = nested;
  assert(host_link_register(&handler) == ESP_OK);
  uint8_t output[TEST_OUTPUT_BYTES];
  host_link_dispatch_request_t request = make_request(TEST_COMMAND, output);
  assert(host_link_dispatch_invoke(&request));
  assert(s_self_result == ESP_ERR_INVALID_STATE && s_parent_result == ESP_ERR_INVALID_STATE);
  assert(host_link_unregister(TEST_CATEGORY, 1) == ESP_OK);
}

#include "tos_app_ctx.h"
#define TOS_CAP_HOSTLINK 0x40
static const char *REG_TAG = "CTX_TEST";
static tos_app_ctx_t *s_context;
static bool s_has_capability = true;
static unsigned s_console_removals;

tos_app_ctx_t *tos_app_ctx_current(void) { return s_context; }
bool tos_app_cap_check(uint32_t cap) {
  assert(cap == TOS_CAP_HOSTLINK);
  return s_has_capability;
}
static void esp_console_cmd_deregister(const char *command) {
  assert(strcmp(command, "retained_console") == 0);
  s_console_removals++;
}

/* APP_BOOKKEEPING */

static uint8_t failed_self_removal(uint16_t command, const uint8_t *payload, uint16_t length,
                                   uint8_t *out, uint16_t capacity, uint16_t *out_length) {
  (void)command;
  (void)payload;
  (void)length;
  (void)out;
  (void)capacity;
  (void)out_length;
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_ERR_INVALID_STATE);
  assert(tos_app_regs_has_hostlink(s_context->regs, TEST_CATEGORY, 1));
  return SPI_STATUS_OK;
}

static void app_bookkeeping(void) {
  tos_app_regs_t first = {0}, second = {0};
  tos_app_ctx_t app_first = {.regs = &first}, app_second = {.regs = &second};
  first.items[0].kind = 0;
  strcpy(first.items[0].console_cmd, "retained_console");
  first.count = 1;
  host_link_handler_t handler = make_handler(TEST_CATEGORY, 1, 3);
  s_context = &app_first;
  s_has_capability = false;
  assert(api_host_link_register(&handler) == ESP_ERR_NOT_SUPPORTED);
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_ERR_NOT_SUPPORTED);
  s_has_capability = true;
  assert(api_host_link_register(&handler) == ESP_OK && first.count == 2);
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_OK && first.count == 1);
  assert(first.items[0].kind == 0);
  s_context = &app_second;
  assert(api_host_link_register(&handler) == ESP_OK && second.count == 1);
  s_context = &app_first;
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_ERR_NOT_FOUND);
  tos_app_regs_teardown(&first);
  assert(s_console_removals == 1 && first.count == 0);
  uint8_t output[TEST_OUTPUT_BYTES];
  host_link_dispatch_request_t request = make_request(TEST_COMMAND, output);
  assert(host_link_dispatch_invoke(&request));
  s_context = &app_second;
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_OK && second.count == 0);
  handler.handle = failed_self_removal;
  assert(api_host_link_register(&handler) == ESP_OK);
  assert(host_link_dispatch_invoke(&request) && second.count == 1);
  assert(api_host_link_unregister(TEST_CATEGORY, 1) == ESP_OK && second.count == 0);
  second.count = TOS_MAX_APP_REGS;
  assert(api_host_link_register(&handler) == ESP_ERR_NO_MEM);
  assert(!host_link_dispatch_invoke(&request));
  app_second.regs = NULL;
  assert(api_host_link_register(&handler) == ESP_ERR_NO_MEM);
  assert(!tos_app_regs_has_hostlink(NULL, TEST_CATEGORY, 1));
  tos_app_regs_forget_hostlink(NULL, TEST_CATEGORY, 1);
  s_context = NULL;
}

int main(void) {
  initialization_and_ranges();
  bounded_responses();
  retirement_race();
  recursive_removal();
  app_bookkeeping();
  puts("PASS: concurrent initialization, overlap/cap rejection, bounded responses, in-flight retirement, concurrent unregister, nested self-removal, slot reuse and app teardown bookkeeping");
  vSemaphoreDelete(s_lock);
  assert(atomic_load(&s_created) == atomic_load(&s_deleted));
  return 0;
}
