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

#include "quartermaster_upload_http.h"
#include "qm_upload.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "sys_prio.h"
#include "wifi_service.h"
#include "ota_http.h"
#include "ota_service.h"
#include "ota_migration_rpc.h"
#define QM_HTTP_STACK       8192U
#define QM_HTTP_TIMEOUT     5000
#define QM_HTTP_IDLE_US     30000000LL
#define QM_HTTP_DEADLINE_US 600000000LL
#define QM_HTTP_BOUNDARY    "QuartermasterHighboyCsv"
typedef struct {
  qm_upload_begin_t request;
  char keys[2][QM_UPLOAD_KEY_BYTES];
  uint16_t key_length[2];
  uint8_t chunk[QM_UPLOAD_CHUNK];
  uint16_t pending, last_length;
  uint32_t last_offset;
  bool start, cancel;
  int64_t touched, started;
  char reply[QM_UPLOAD_REPLY_BYTES + 1];
  char auth[720];
} qm_http_job_t;
static const char *TAG = "QM_UPLOAD_HTTP";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static qm_http_job_t *s_job;
static qm_upload_wire_t s_status;
bool quartermaster_upload_http_active(void) {
  portENTER_CRITICAL(&s_lock);
  bool active = s_status.active;
  portEXIT_CRITICAL(&s_lock);
  return active;
}
static bool cancelled(qm_http_job_t *job) {
  portENTER_CRITICAL(&s_lock);
  bool stop = job->cancel || esp_timer_get_time() - job->touched > QM_HTTP_IDLE_US ||
              esp_timer_get_time() - job->started > QM_HTTP_DEADLINE_US;
  portEXIT_CRITICAL(&s_lock);
  return stop;
}
static void state(unsigned value) {
  portENTER_CRITICAL(&s_lock);
  s_status.state = value;
  portEXIT_CRITICAL(&s_lock);
}
static bool write_all(esp_http_client_handle_t client,
                      const char *data,
                      size_t length,
                      qm_http_job_t *job,
                      bool payload) {
  while (length) {
    if (cancelled(job))
      return false;
    int n = esp_http_client_write(client, data, (int)length);
    if (n <= 0 || (size_t)n > length)
      return false;
    data += n;
    length -= (size_t)n;
    if (payload) {
      portENTER_CRITICAL(&s_lock);
      s_status.sent += (uint32_t)n;
      portEXIT_CRITICAL(&s_lock);
    }
  }
  return true;
}
static void worker(void *argument) {
  qm_http_job_t *job = argument;
  esp_http_client_handle_t client = NULL;
  unsigned error = QM_UPLOAD_CONNECTION;
  char head[256], tail[80], filename[40];
  head[0] = tail[0] = 0;
  for (;;) {
    portENTER_CRITICAL(&s_lock);
    bool start = job->start;
    portEXIT_CRITICAL(&s_lock);
    if (start)
      break;
    if (cancelled(job))
      goto finished;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (!wifi_service_is_connected()) {
    error = QM_UPLOAD_NETWORK;
    goto finished;
  }
  snprintf(
      filename, sizeof(filename), "quartermaster-%08lx.csv", (unsigned long)job->request.file_id);
  if (job->request.site != QM_SITE_WARDRIFT) {
    snprintf(head,
             sizeof(head),
             "--" QM_HTTP_BOUNDARY "\r\nContent-Disposition: form-data; name=\"file\"; "
             "filename=\"%s\"\r\nContent-Type: text/csv\r\n\r\n",
             filename);
    snprintf(tail, sizeof(tail), "\r\n--" QM_HTTP_BOUNDARY "--\r\n");
  }
  esp_http_client_config_t config = {.url = qm_upload_url(job->request.site),
                                     .method = HTTP_METHOD_POST,
                                     .timeout_ms = QM_HTTP_TIMEOUT,
                                     .disable_auto_redirect = true,
                                     .crt_bundle_attach = esp_crt_bundle_attach,
                                     .buffer_size = 1024,
                                     .buffer_size_tx = 1024,
                                     .user_agent = "Quartermaster-Highboy/1"};
  client = esp_http_client_init(&config);
  if (!client)
    goto finished;
  if (esp_http_client_set_header(client, "Accept", "application/json") != ESP_OK ||
      esp_http_client_set_header(client,
                                 "Content-Type",
                                 job->request.site == QM_SITE_WARDRIFT
                                     ? "text/csv"
                                     : "multipart/form-data; boundary=" QM_HTTP_BOUNDARY) != ESP_OK)
    goto finished;
  if (job->request.site == QM_SITE_WIGLE) {
    char pair[QM_UPLOAD_KEY_BYTES * 2];
    snprintf(pair, sizeof(pair), "%s:%s", job->keys[0], job->keys[1]);
    size_t n = 0;
    memcpy(job->auth, "Basic ", 6);
    int rc = mbedtls_base64_encode((unsigned char *)job->auth + 6,
                                   sizeof(job->auth) - 7,
                                   &n,
                                   (const unsigned char *)pair,
                                   strlen(pair));
    qm_upload_wipe(pair, sizeof(pair));
    if (rc) {
      error = QM_UPLOAD_KEYS;
      goto finished;
    }
    job->auth[n + 6] = 0;
    if (esp_http_client_set_header(client, "Authorization", job->auth) != ESP_OK)
      goto finished;
  } else if (esp_http_client_set_header(client, "X-API-Key", job->keys[0]) != ESP_OK)
    goto finished;
  if (job->request.site == QM_SITE_WARDRIFT &&
      esp_http_client_set_header(client, "X-File-Name", filename) != ESP_OK)
    goto finished;
  state(QM_UPLOAD_CONNECTING);
  if (esp_http_client_open(client, (int)(strlen(head) + job->request.bytes + strlen(tail))) !=
      ESP_OK)
    goto finished;
  if (!write_all(client, head, strlen(head), job, false))
    goto finished;
  state(QM_UPLOAD_SENDING);
  uint32_t sent = 0;
  while (sent < job->request.bytes) {
    if (cancelled(job))
      goto finished;
    portENTER_CRITICAL(&s_lock);
    uint16_t n = job->pending;
    portEXIT_CRITICAL(&s_lock);
    if (!n) {
      vTaskDelay(pdMS_TO_TICKS(2));
      continue;
    }
    if (!write_all(client, (const char *)job->chunk, n, job, true))
      goto finished;
    sent += n;
    portENTER_CRITICAL(&s_lock);
    job->pending = 0;
    portEXIT_CRITICAL(&s_lock);
  }
  error = QM_UPLOAD_UNCERTAIN;
  if (!write_all(client, tail, strlen(tail), job, false))
    goto finished;
  state(QM_UPLOAD_RECEIPT);
  if (esp_http_client_fetch_headers(client) < 0)
    goto finished;
  unsigned status = esp_http_client_get_status_code(client);
  size_t used = 0;
  while (used < QM_UPLOAD_REPLY_BYTES) {
    if (cancelled(job))
      goto finished;
    int n = esp_http_client_read(client, job->reply + used, (int)(QM_UPLOAD_REPLY_BYTES - used));
    if (n < 0)
      goto finished;
    if (!n)
      break;
    used += (size_t)n;
  }
  if (!esp_http_client_is_complete_data_received(client)) {
    error = QM_UPLOAD_REPLY;
    goto finished;
  }
  qm_upload_wire_t result = {0};
  qm_upload_reply(job->request.site, status, job->reply, used, &result);
  if (!strcmp(result.receipt, job->keys[0]) || !strcmp(result.receipt, job->keys[1]))
    result.receipt[0] = 0;
  portENTER_CRITICAL(&s_lock);
  s_status.state = result.state;
  s_status.error = result.error;
  s_status.http_status = result.http_status;
  memcpy(s_status.receipt, result.receipt, sizeof(s_status.receipt));
  portEXIT_CRITICAL(&s_lock);
  error = QM_UPLOAD_OK;
finished:
  if (client)
    esp_http_client_cleanup(client);
  bool stopped = cancelled(job);
  portENTER_CRITICAL(&s_lock);
  if (!qm_upload_finished(s_status.state)) {
    s_status.state = stopped ? QM_UPLOAD_CANCELLED : QM_UPLOAD_FAILED;
    s_status.error = stopped ? QM_UPLOAD_OK : error;
  }
  portEXIT_CRITICAL(&s_lock);
  qm_upload_wipe(job->keys, sizeof(job->keys));
  qm_upload_wipe(job->auth, sizeof(job->auth));
  qm_upload_wipe(job->reply, sizeof(job->reply));
  if (error != QM_UPLOAD_OK && !stopped)
    ESP_LOGW(TAG, "Upload failed (%u)", error);
  while (!cancelled(job))
    vTaskDelay(pdMS_TO_TICKS(10));
  portENTER_CRITICAL(&s_lock);
  s_job = NULL;
  s_status.active = false;
  portEXIT_CRITICAL(&s_lock);
  qm_upload_wipe(job, sizeof(*job));
  free(job);
  vTaskDeleteWithCaps(NULL);
}
uint8_t quartermaster_upload_http_dispatch(
    spi_id_t command, const uint8_t *data, uint8_t length, uint8_t *out, uint8_t *out_length) {
  *out_length = 0;
  if (!data || !out)
    return SPI_STATUS_INVALID_ARG;
  if (command == SPI_ID_QM_UPLOAD_BEGIN) {
    qm_upload_begin_t request;
    if (length != sizeof(request))
      return SPI_STATUS_INVALID_ARG;
    memcpy(&request, data, sizeof(request));
    if (!request.token || request.site >= QM_SITE_COUNT || !request.bytes ||
        request.bytes > QM_UPLOAD_LIMIT ||
        (request.site == QM_SITE_WARDRIFT && request.bytes > QM_WARDRIFT_LIMIT))
      return SPI_STATUS_INVALID_ARG;
    if (ota_http_is_active() || ota_migration_rpc_is_active())
      return SPI_STATUS_BUSY;
    spi_ota_status_t ota;
    ota_service_get_status(&ota);
    if (ota.state == SPI_OTA_STATE_ERASING || ota.state == SPI_OTA_STATE_READY ||
        ota.state == SPI_OTA_STATE_RECEIVING)
      return SPI_STATUS_BUSY;
    portENTER_CRITICAL(&s_lock);
    bool active = s_status.active;
    bool same = active && s_job && !memcmp(&s_job->request, &request, sizeof(request));
    portEXIT_CRITICAL(&s_lock);
    if (active)
      return same ? SPI_STATUS_OK : SPI_STATUS_BUSY;
    qm_http_job_t *job = heap_caps_calloc(1, sizeof(*job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!job) {
      ESP_LOGE(TAG, "Upload allocation failed");
      return SPI_STATUS_ERROR;
    }
    job->request = request;
    job->touched = job->started = esp_timer_get_time();
    portENTER_CRITICAL(&s_lock);
    s_job = job;
    memset(&s_status, 0, sizeof(s_status));
    s_status.token = request.token;
    s_status.state = QM_UPLOAD_PREPARING;
    s_status.active = true;
    portEXIT_CRITICAL(&s_lock);
    if (xTaskCreatePinnedToCoreWithCaps(worker,
                                        "qm_upload",
                                        QM_HTTP_STACK,
                                        job,
                                        SYS_PRIO_BACKGROUND_LO,
                                        NULL,
                                        SYS_CORE_MAIN,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      portENTER_CRITICAL(&s_lock);
      s_job = NULL;
      s_status.active = false;
      portEXIT_CRITICAL(&s_lock);
      qm_upload_wipe(job, sizeof(*job));
      free(job);
      ESP_LOGE(TAG, "Upload worker unavailable");
      return SPI_STATUS_ERROR;
    }
    return SPI_STATUS_OK;
  }
  if (length < sizeof(uint32_t))
    return SPI_STATUS_INVALID_ARG;
  uint32_t token;
  memcpy(&token, data, sizeof(token));
  portENTER_CRITICAL(&s_lock);
  uint8_t status = SPI_STATUS_OK;
  qm_http_job_t *job = s_job;
  if (token != s_status.token || !token) {
    status = SPI_STATUS_INVALID_ARG;
    goto done;
  }
  if (command == SPI_ID_QM_UPLOAD_STATUS) {
    if (length != sizeof(token)) {
      status = SPI_STATUS_INVALID_ARG;
      goto done;
    }
    if (job)
      job->touched = esp_timer_get_time();
    memcpy(out, &s_status, sizeof(s_status));
    *out_length = sizeof(s_status);
    goto done;
  }
  if (!job) {
    status = command == SPI_ID_QM_UPLOAD_CANCEL ? SPI_STATUS_OK : SPI_STATUS_INVALID_ARG;
    goto done;
  }
  if (command == SPI_ID_QM_UPLOAD_CANCEL) {
    if (length != sizeof(token))
      status = SPI_STATUS_INVALID_ARG;
    else
      job->cancel = true;
    goto done;
  }
  if (job->cancel) {
    status = SPI_STATUS_BUSY;
    goto done;
  }
  job->touched = esp_timer_get_time();
  if (command == SPI_ID_QM_UPLOAD_OPEN) {
    if (length != sizeof(token) || !job->key_length[0] ||
        (job->request.site == QM_SITE_WIGLE && !job->key_length[1]))
      status = SPI_STATUS_INVALID_ARG;
    else
      job->start = true;
    goto done;
  }
  qm_upload_chunk_t chunk;
  if (length != sizeof(chunk)) {
    status = SPI_STATUS_INVALID_ARG;
    goto done;
  }
  memcpy(&chunk, data, sizeof(chunk));
  if (!chunk.length || chunk.length > QM_UPLOAD_CHUNK) {
    status = SPI_STATUS_INVALID_ARG;
    goto done;
  }
  if (command == SPI_ID_QM_UPLOAD_KEY) {
    if (job->start || chunk.field > 1 || chunk.offset > QM_UPLOAD_KEY_BYTES - 1 ||
        chunk.length > QM_UPLOAD_KEY_BYTES - 1 - chunk.offset) {
      status = SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    for (size_t i = 0; i < chunk.length; i++)
      if (chunk.data[i] < 33 || chunk.data[i] > 126 ||
          (job->request.site == QM_SITE_WIGLE && chunk.field == 0 && chunk.data[i] == ':')) {
        status = SPI_STATUS_INVALID_ARG;
        goto wiped;
      }
    if (chunk.offset < job->key_length[chunk.field]) {
      status = chunk.offset + chunk.length <= job->key_length[chunk.field] &&
                       !memcmp(job->keys[chunk.field] + chunk.offset, chunk.data, chunk.length)
                   ? SPI_STATUS_OK
                   : SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    if (chunk.offset != job->key_length[chunk.field]) {
      status = SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    memcpy(job->keys[chunk.field] + chunk.offset, chunk.data, chunk.length);
    job->key_length[chunk.field] += chunk.length;
  } else if (command == SPI_ID_QM_UPLOAD_DATA) {
    if (s_status.state != QM_UPLOAD_SENDING || chunk.field || chunk.offset > job->request.bytes ||
        chunk.length > job->request.bytes - chunk.offset) {
      status = SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    if (chunk.offset < s_status.accepted) {
      status = chunk.offset == job->last_offset && chunk.length == job->last_length &&
                       !memcmp(job->chunk, chunk.data, chunk.length)
                   ? SPI_STATUS_OK
                   : SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    if (chunk.offset != s_status.accepted) {
      status = SPI_STATUS_INVALID_ARG;
      goto wiped;
    }
    if (job->pending) {
      status = SPI_STATUS_BUSY;
      goto wiped;
    }
    memcpy(job->chunk, chunk.data, chunk.length);
    job->pending = job->last_length = chunk.length;
    job->last_offset = chunk.offset;
    s_status.accepted += chunk.length;
  } else
    status = SPI_STATUS_UNSUPPORTED;
wiped:
  qm_upload_wipe(&chunk, sizeof(chunk));
done:
  portEXIT_CRITICAL(&s_lock);
  return status;
}
