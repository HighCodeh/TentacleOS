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

#include "tos_api_uhf.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link_local_rf.h"
#include "led_control.h"
#include "uhf_service.h"
#include "tos_api.h"
#include "tos_app_ctx.h"

#define UHF_GATE_MS      1000U
#define UHF_STOP_POLL_MS 20U
#define UHF_PATH_BYTES   160U
#define UHF_OUTPUT_DIR   "/sdcard/uhf"
#define UHF_TEXT_MIN     0x20U
#define UHF_TEXT_MAX     0x7EU

static const char *TAG = "UHF_API";
static void *s_owner;
static EXT_RAM_BSS_ATTR uhf_snapshot_t s_copy;

_Static_assert(sizeof(tos_uhf_snapshot_t) == sizeof(uhf_snapshot_t), "UHF snapshot ABI");
_Static_assert(offsetof(tos_uhf_snapshot_t, tags) == offsetof(uhf_snapshot_t, tags), "UHF tag ABI");

static esp_err_t gate(bool opening) {
  if (tos_app_ctx_current() == NULL || !tos_app_cap_check(TOS_CAP_USB_HOST | TOS_CAP_RADIO_RX))
    return ESP_ERR_NOT_SUPPORTED;
  if (!host_local_rf_is_ready() || !host_local_rf_lock(UHF_GATE_MS))
    return ESP_ERR_TIMEOUT;
  void *self = xTaskGetCurrentTaskHandle();
  if ((opening && ((s_owner != NULL && s_owner != self) || uhf_service_running() ||
                   tos_api_get()->should_stop())) ||
      (!opening && s_owner != self)) {
    host_local_rf_unlock();
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

static esp_err_t start(void) {
  esp_err_t err = gate(true);
  if (err != ESP_OK)
    return err;
  err = uhf_service_start();
  if (err == ESP_OK)
    s_owner = xTaskGetCurrentTaskHandle();
  host_local_rf_unlock();
  return err;
}

static esp_err_t get(tos_uhf_snapshot_t *out) {
  if (out == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  err = uhf_service_get(&s_copy);
  if (err == ESP_OK)
    memcpy(out, &s_copy, sizeof(*out));
  host_local_rf_unlock();
  return err;
}

static esp_err_t stop(void) {
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  uhf_service_stop();
  host_local_rf_unlock();
  return ESP_OK;
}

static esp_err_t pause_capture(bool paused) {
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  err = uhf_service_pause(paused);
  host_local_rf_unlock();
  return err;
}

static esp_err_t clear(void) {
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  err = uhf_service_clear();
  host_local_rf_unlock();
  return err;
}

static bool write_text(FILE *file, const char *text) {
  if (fputc('"', file) == EOF)
    return false;
  if (strchr("=+-@", text[0]) != NULL && text[0] != 0 && fputc(39, file) == EOF)
    return false;
  for (size_t i = 0; text[i] != 0; i++) {
    if (text[i] == '"' && fputc('"', file) == EOF)
      return false;
    if (fputc(text[i], file) == EOF)
      return false;
  }
  return fputc('"', file) != EOF;
}

static esp_err_t save(const tos_uhf_snapshot_t *snapshot, char *out_path, size_t capacity) {
  if (out_path != NULL && capacity > 0)
    out_path[0] = 0;
  if (snapshot == NULL || out_path == NULL || capacity < UHF_PATH_BYTES ||
      snapshot->stored_tags == 0 || snapshot->stored_tags > TOS_UHF_MAX_TAGS)
    return ESP_ERR_INVALID_ARG;
  for (uint32_t i = 0; i < snapshot->stored_tags; i++) {
    size_t length = strnlen(snapshot->tags[i].text, TOS_UHF_TAG_BYTES);
    if (length == 0 || length == TOS_UHF_TAG_BYTES)
      return ESP_ERR_INVALID_ARG;
    for (size_t j = 0; j < length; j++) {
      unsigned char c = (unsigned char)snapshot->tags[i].text[j];
      if (c < UHF_TEXT_MIN || c > UHF_TEXT_MAX)
        return ESP_ERR_INVALID_ARG;
    }
  }
  if (tos_app_ctx_current() == NULL ||
      !tos_app_cap_check(TOS_CAP_USB_HOST | TOS_CAP_RADIO_RX | TOS_CAP_FS_WRITE))
    return ESP_ERR_NOT_SUPPORTED;
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  char path[UHF_PATH_BYTES];
  FILE *file = NULL;
  bool created = false;
  if (mkdir(UHF_OUTPUT_DIR, S_IRWXU) != 0 && errno != EEXIST) {
    err = ESP_FAIL;
    goto cleanup;
  }
  snprintf(path,
           sizeof(path),
           UHF_OUTPUT_DIR "/inventory-%lld-%lu.csv",
           (long long)esp_timer_get_time(),
           (unsigned long)snapshot->sequence);
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
  if (fd < 0) {
    err = ESP_FAIL;
    goto cleanup;
  }
  created = true;
  file = fdopen(fd, "w");
  if (file == NULL) {
    close(fd);
    err = ESP_FAIL;
    goto cleanup;
  }
  if (fprintf(file, "tag_id,read_count,first_seen_ms,last_seen_ms\n") < 0) {
    err = ESP_FAIL;
    goto cleanup;
  }
  for (uint32_t i = 0; i < snapshot->stored_tags; i++) {
    const tos_uhf_tag_t *tag = &snapshot->tags[i];
    if (!write_text(file, tag->text) || fprintf(file,
                                                ",%lu,%lu,%lu\n",
                                                (unsigned long)tag->reads,
                                                (unsigned long)tag->first_seen_ms,
                                                (unsigned long)tag->last_seen_ms) < 0) {
      err = ESP_FAIL;
      goto cleanup;
    }
  }
  if (fflush(file) != 0 || fsync(fileno(file)) != 0)
    err = ESP_FAIL;
cleanup:
  if (file != NULL && fclose(file) != 0)
    err = ESP_FAIL;
  if (err == ESP_OK) {
    strlcpy(out_path, path, capacity);
    ESP_LOGI(TAG, "Saved %s", path);
    led_signal_info();
  } else {
    if (created)
      unlink(path);
    ESP_LOGE(TAG, "Save failed: %s", esp_err_to_name(err));
    led_signal_error();
  }
  host_local_rf_unlock();
  return err;
}

void tos_api_uhf_cancel_owner(void *owner) {
  if (owner == NULL || !host_local_rf_is_ready())
    return;
  while (!host_local_rf_lock(UHF_GATE_MS))
    vTaskDelay(pdMS_TO_TICKS(UHF_STOP_POLL_MS));
  if (s_owner == owner) {
    uhf_service_stop();
    // The worker owns only native buffers; it may drain after the app unloads.
    s_owner = NULL;
  }
  host_local_rf_unlock();
}

const tos_uhf_api_t tos_uhf_api_impl = {
    .start = start,
    .get = get,
    .pause = pause_capture,
    .clear = clear,
    .stop = stop,
    .save = save,
};
