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

#include "host_link_dispatch.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "host_link_files.h"
#include "spi_protocol.h"

#define HOST_LINK_MAX_HANDLERS      32
#define HOST_LINK_RETIRE_POLL_TICKS 1

typedef struct {
  host_link_handler_t handler;
  uint32_t in_flight;
  uint32_t waiters;
  bool is_used;
  bool is_retiring;
} host_link_dispatch_slot_t;

typedef struct host_link_dispatch_invocation {
  host_link_dispatch_slot_t *slot;
  struct host_link_dispatch_invocation *previous;
} host_link_dispatch_invocation_t;

static const char *TAG = "HOST_DISP";
static host_link_dispatch_slot_t s_slots[HOST_LINK_MAX_HANDLERS];
static SemaphoreHandle_t s_lock;
static __thread host_link_dispatch_invocation_t *s_invocation;

static SemaphoreHandle_t ensure_lock(void);
static bool is_invoking(const host_link_dispatch_slot_t *slot);

esp_err_t host_link_register(const host_link_handler_t *handler) {
  if (handler == NULL || handler->handle == NULL || handler->op_min > handler->op_max ||
      handler->out_cap > HOST_FILE_CHUNK)
    return ESP_ERR_INVALID_ARG;
  SemaphoreHandle_t lock = ensure_lock();
  if (lock == NULL)
    return ESP_ERR_NO_MEM;

  esp_err_t err = ESP_OK;
  host_link_dispatch_slot_t *available = NULL;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (size_t i = 0; i < HOST_LINK_MAX_HANDLERS; i++) {
    host_link_dispatch_slot_t *slot = &s_slots[i];
    if (!slot->is_used) {
      if (available == NULL)
        available = slot;
      continue;
    }
    if (slot->handler.category == handler->category && handler->op_min <= slot->handler.op_max &&
        slot->handler.op_min <= handler->op_max) {
      ESP_LOGW(TAG,
               "handler cat 0x%02X op 0x%02X overlaps a registered range",
               handler->category,
               handler->op_min);
      err = ESP_ERR_INVALID_STATE;
      goto cleanup;
    }
  }
  if (available == NULL) {
    ESP_LOGE(TAG, "dispatch table full (%d)", HOST_LINK_MAX_HANDLERS);
    err = ESP_ERR_NO_MEM;
    goto cleanup;
  }
  *available = (host_link_dispatch_slot_t){.handler = *handler, .is_used = true};

cleanup:
  xSemaphoreGive(lock);
  return err;
}

esp_err_t host_link_unregister(uint8_t category, uint8_t op_min) {
  SemaphoreHandle_t lock = __atomic_load_n(&s_lock, __ATOMIC_ACQUIRE);
  if (lock == NULL)
    return ESP_ERR_NOT_FOUND;

  xSemaphoreTake(lock, portMAX_DELAY);
  host_link_dispatch_slot_t *slot = NULL;
  for (size_t i = 0; i < HOST_LINK_MAX_HANDLERS; i++) {
    if (s_slots[i].is_used && s_slots[i].handler.category == category &&
        s_slots[i].handler.op_min == op_min) {
      slot = &s_slots[i];
      break;
    }
  }
  if (slot == NULL || is_invoking(slot)) {
    xSemaphoreGive(lock);
    return slot == NULL ? ESP_ERR_NOT_FOUND : ESP_ERR_INVALID_STATE;
  }
  slot->is_retiring = true;
  slot->waiters++;
  while (slot->in_flight != 0) {
    xSemaphoreGive(lock);
    vTaskDelay(HOST_LINK_RETIRE_POLL_TICKS);
    xSemaphoreTake(lock, portMAX_DELAY);
  }
  slot->waiters--;
  if (slot->waiters == 0)
    memset(slot, 0, sizeof(*slot));
  xSemaphoreGive(lock);
  return ESP_OK;
}

bool host_link_dispatch_invoke(host_link_dispatch_request_t *request) {
  if (request == NULL)
    return false;
  request->out_length = 0;
  request->status = SPI_STATUS_INVALID_ARG;
  SemaphoreHandle_t lock = __atomic_load_n(&s_lock, __ATOMIC_ACQUIRE);
  if (lock == NULL)
    return false;

  uint8_t category = (uint8_t)(request->command >> 8);
  uint8_t operation = (uint8_t)request->command;
  host_link_dispatch_slot_t *slot = NULL;
  xSemaphoreTake(lock, portMAX_DELAY);
  for (size_t i = 0; i < HOST_LINK_MAX_HANDLERS; i++) {
    host_link_dispatch_slot_t *candidate = &s_slots[i];
    if (candidate->is_used && !candidate->is_retiring && candidate->handler.category == category &&
        operation >= candidate->handler.op_min && operation <= candidate->handler.op_max) {
      slot = candidate;
      break;
    }
  }
  if (slot == NULL) {
    xSemaphoreGive(lock);
    return false;
  }
  if ((request->length != 0 && request->payload == NULL) ||
      (request->capacity != 0 && request->out == NULL)) {
    xSemaphoreGive(lock);
    return true;
  }
  host_link_handler_t handler = slot->handler;
  slot->in_flight++;
  xSemaphoreGive(lock);

  uint16_t capacity = handler.out_cap < request->capacity ? handler.out_cap : request->capacity;
  host_link_dispatch_invocation_t invocation = {.slot = slot, .previous = s_invocation};
  s_invocation = &invocation;
  request->status = handler.handle(request->command,
                                   request->payload,
                                   request->length,
                                   request->out,
                                   capacity,
                                   &request->out_length);
  s_invocation = invocation.previous;
  if (request->out_length > capacity) {
    request->out_length = 0;
    request->status = SPI_STATUS_ERROR;
  }

  xSemaphoreTake(lock, portMAX_DELAY);
  slot->in_flight--;
  xSemaphoreGive(lock);
  return true;
}

static SemaphoreHandle_t ensure_lock(void) {
  SemaphoreHandle_t lock = __atomic_load_n(&s_lock, __ATOMIC_ACQUIRE);
  if (lock != NULL)
    return lock;
  SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
  if (candidate == NULL) {
    ESP_LOGE(TAG, "Cannot allocate dispatch mutex");
    return NULL;
  }
  if (__atomic_compare_exchange_n(
          &s_lock, &lock, candidate, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    return candidate;
  vSemaphoreDelete(candidate);
  return lock;
}

static bool is_invoking(const host_link_dispatch_slot_t *slot) {
  for (host_link_dispatch_invocation_t *invocation = s_invocation; invocation != NULL;
       invocation = invocation->previous) {
    if (invocation->slot == slot)
      return true;
  }
  return false;
}
