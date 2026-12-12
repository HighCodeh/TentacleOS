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

#include "nfc_profile_catalog.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sys_prio.h"

#define CATALOG_STACK_BYTES 4096U

typedef struct {
  nfc_profile_query_t query;
  nfc_profile_page_t page;
} nfc_profile_catalog_job_t;

static const char *TAG = "NFC_CATALOG";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static const void *s_owner;
static nfc_profile_catalog_job_t *s_job;
static uint32_t s_ticket;
static bool s_is_running;
static bool s_is_releasing;
static esp_err_t s_error;

static bool should_cancel(void *context);
static void worker(void *argument);

esp_err_t nfc_profile_catalog_start(const void *owner,
                                    const nfc_profile_query_t *query,
                                    uint32_t *out_ticket) {
  if (out_ticket == NULL)
    return ESP_ERR_INVALID_ARG;
  *out_ticket = 0;
  if (owner == NULL || query == NULL || query->identity.uid_len == 0 ||
      query->identity.uid_len > NFC_PROFILE_UID_CAPACITY)
    return ESP_ERR_INVALID_ARG;
  portENTER_CRITICAL(&s_lock);
  if (s_is_running || (s_owner != NULL && s_owner != owner)) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  nfc_profile_catalog_job_t *old_job = s_job;
  s_job = NULL;
  s_owner = owner;
  s_is_running = true;
  s_is_releasing = false;
  s_error = ESP_OK;
  if (++s_ticket == 0)
    ++s_ticket;
  uint32_t ticket = s_ticket;
  portEXIT_CRITICAL(&s_lock);
  free(old_job);

  esp_err_t error = ESP_ERR_NO_MEM;
  nfc_profile_catalog_job_t *job =
      heap_caps_calloc(1, sizeof(*job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (job == NULL) {
    ESP_LOGE(TAG, "Cannot allocate catalog page");
    goto cleanup;
  }
  job->query = *query;
  job->query.should_cancel = should_cancel;
  job->query.context = NULL;
  portENTER_CRITICAL(&s_lock);
  s_job = job;
  portEXIT_CRITICAL(&s_lock);
  if (xTaskCreatePinnedToCore(worker,
                              "nfc_catalog",
                              CATALOG_STACK_BYTES,
                              job,
                              SYS_PRIO_SERVICE_LO,
                              NULL,
                              SYS_CORE_RADIO) != pdPASS) {
    ESP_LOGE(TAG, "Cannot create catalog worker");
    goto cleanup;
  }
  *out_ticket = ticket;
  return ESP_OK;
cleanup:
  portENTER_CRITICAL(&s_lock);
  s_job = NULL;
  s_owner = NULL;
  s_is_running = false;
  s_is_releasing = false;
  s_error = error;
  portEXIT_CRITICAL(&s_lock);
  free(job);
  return error;
}

esp_err_t nfc_profile_catalog_get(const void *owner,
                                  uint32_t ticket,
                                  nfc_profile_catalog_status_t *out_status,
                                  nfc_profile_page_t *out_page) {
  if (owner == NULL || ticket == 0 || out_status == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_status, 0, sizeof(*out_status));
  if (out_page != NULL)
    memset(out_page, 0, sizeof(*out_page));
  portENTER_CRITICAL(&s_lock);
  if (s_owner != owner || ticket != s_ticket || s_is_releasing) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  out_status->is_running = s_is_running;
  out_status->error = s_error;
  if (!s_is_running && s_error == ESP_OK && out_page != NULL && s_job != NULL)
    *out_page = s_job->page;
  portEXIT_CRITICAL(&s_lock);
  return ESP_OK;
}

esp_err_t nfc_profile_catalog_release(const void *owner) {
  if (owner == NULL)
    return ESP_ERR_INVALID_ARG;
  nfc_profile_catalog_job_t *job = NULL;
  portENTER_CRITICAL(&s_lock);
  if (s_owner != NULL && s_owner != owner) {
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  if (s_is_running) {
    s_is_releasing = true;
    portEXIT_CRITICAL(&s_lock);
    return ESP_ERR_INVALID_STATE;
  }
  job = s_job;
  s_job = NULL;
  s_owner = NULL;
  s_is_releasing = false;
  portEXIT_CRITICAL(&s_lock);
  free(job);
  return ESP_OK;
}

bool nfc_profile_catalog_is_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool is_running = s_is_running;
  portEXIT_CRITICAL(&s_lock);
  return is_running;
}

static bool should_cancel(void *context) {
  (void)context;
  portENTER_CRITICAL(&s_lock);
  bool is_releasing = s_is_releasing;
  portEXIT_CRITICAL(&s_lock);
  return is_releasing;
}

static void worker(void *argument) {
  nfc_profile_catalog_job_t *job = argument;
  esp_err_t error = nfc_profile_list(&job->query, &job->page);
  portENTER_CRITICAL(&s_lock);
  bool is_releasing = s_is_releasing;
  s_error = error;
  if (is_releasing) {
    s_job = NULL;
    s_owner = NULL;
    s_is_releasing = false;
  }
  s_is_running = false;
  portEXIT_CRITICAL(&s_lock);
  if (is_releasing)
    free(job);
  vTaskDelete(NULL);
}
