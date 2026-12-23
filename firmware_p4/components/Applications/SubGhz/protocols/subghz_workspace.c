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

#include "subghz_workspace.h"

#include <setjmp.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

#define ARENA_SIZE      (512U * 1024U)
#define ARENA_ALIGNMENT 16U

static uint8_t *s_arena;
static size_t s_used;
static esp_err_t s_failure;
static jmp_buf s_fault;
static atomic_flag s_lock = ATOMIC_FLAG_INIT;
#ifdef ESP_PLATFORM
static const char *TAG = "SUBGHZ_WORKSPACE";
#endif

_Noreturn void subghz_workspace_fault(void) {
  if (s_failure == 0)
    s_failure = ESP_ERR_INVALID_RESPONSE;
  longjmp(s_fault, 1);
}

void *subghz_workspace_alloc(size_t size) {
  if (size > ARENA_SIZE || s_used > ARENA_SIZE - size ||
      ARENA_ALIGNMENT > ARENA_SIZE - s_used - size) {
    s_failure = ESP_ERR_NO_MEM;
    subghz_workspace_fault();
  }
  void *result = s_arena + s_used;
  s_used += (size + ARENA_ALIGNMENT - 1U) & ~(ARENA_ALIGNMENT - 1U);
  memset(result, 0, size);
  return result;
}

size_t subghz_workspace_mark(void) {
  return s_used;
}

size_t subghz_workspace_available(void) {
  return ARENA_SIZE - s_used;
}

void subghz_workspace_rewind(size_t mark) {
  if (mark > s_used)
    subghz_workspace_fault();
  s_used = mark;
}

esp_err_t subghz_workspace_run(subghz_workspace_job_cb_t job, void *context) {
  if (atomic_flag_test_and_set(&s_lock))
    return ESP_ERR_INVALID_STATE;
#ifdef ESP_PLATFORM
  s_arena = heap_caps_malloc(ARENA_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  s_arena = malloc(ARENA_SIZE);
#endif
  if (s_arena == NULL) {
#ifdef ESP_PLATFORM
    ESP_LOGE(TAG, "Cannot allocate codec workspace in PSRAM");
#endif
    atomic_flag_clear(&s_lock);
    return ESP_ERR_NO_MEM;
  }
  s_used = 0;
  s_failure = 0;
  esp_err_t result;
  if (setjmp(s_fault) == 0)
    result = job(context);
  else
    result = s_failure;
  free(s_arena);
  s_arena = NULL;
  atomic_flag_clear(&s_lock);
  return result;
}
