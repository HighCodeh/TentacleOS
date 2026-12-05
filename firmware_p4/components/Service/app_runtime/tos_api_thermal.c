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

#include "tos_api_thermal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link_local_rf.h"
#include "led_control.h"
#include "thermal_service.h"
#include "tos_api.h"
#include "tos_app_ctx.h"

#define THERMAL_GATE_MS      1000U
#define THERMAL_STOP_POLL_MS 20U
#define THERMAL_PATH_BYTES   160U
#define THERMAL_OUTPUT_DIR   "/sdcard/thermal"

static const char *TAG = "THERMAL_API";
static void *s_owner;

_Static_assert(sizeof(tos_thermal_snapshot_t) == sizeof(thermal_snapshot_t),
               "Thermal snapshot ABI");
_Static_assert(offsetof(tos_thermal_snapshot_t, pixels_centi_c) ==
                   offsetof(thermal_snapshot_t, pixels_centi_c),
               "Thermal pixels ABI");
_Static_assert(offsetof(tos_thermal_snapshot_t, detail) == offsetof(thermal_snapshot_t, detail),
               "Thermal detail ABI");

static esp_err_t gate(bool opening) {
  if (tos_app_ctx_current() == NULL || !tos_app_cap_check(TOS_CAP_USB_HOST))
    return ESP_ERR_NOT_SUPPORTED;
  if (!host_local_rf_is_ready() || !host_local_rf_lock(THERMAL_GATE_MS))
    return ESP_ERR_TIMEOUT;
  void *self = xTaskGetCurrentTaskHandle();
  if ((opening && ((s_owner != NULL && s_owner != self) || thermal_service_running() ||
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
  err = thermal_service_start();
  if (err == ESP_OK)
    s_owner = xTaskGetCurrentTaskHandle();
  host_local_rf_unlock();
  return err;
}

static esp_err_t get(tos_thermal_snapshot_t *out) {
  if (out == NULL)
    return ESP_ERR_INVALID_ARG;
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  thermal_snapshot_t native;
  err = thermal_service_get(&native);
  if (err == ESP_OK)
    memcpy(out, &native, sizeof(*out));
  host_local_rf_unlock();
  return err;
}

static esp_err_t stop(void) {
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  thermal_service_stop();
  host_local_rf_unlock();
  return ESP_OK;
}

static esp_err_t save(const tos_thermal_snapshot_t *frame, char *out_path, size_t capacity) {
  if (frame == NULL || out_path == NULL || capacity < THERMAL_PATH_BYTES || !frame->has_frame ||
      frame->width != THERMAL_WIDTH || frame->height != THERMAL_HEIGHT)
    return ESP_ERR_INVALID_ARG;
  out_path[0] = '\0';
  if (tos_app_ctx_current() == NULL || !tos_app_cap_check(TOS_CAP_USB_HOST | TOS_CAP_FS_WRITE))
    return ESP_ERR_NOT_SUPPORTED;
  esp_err_t err = gate(false);
  if (err != ESP_OK)
    return err;
  char path[THERMAL_PATH_BYTES];
  FILE *file = NULL;
  bool created = false;
  if (mkdir(THERMAL_OUTPUT_DIR, S_IRWXU) != 0 && errno != EEXIST) {
    err = ESP_FAIL;
    goto cleanup;
  }
  snprintf(path,
           sizeof(path),
           THERMAL_OUTPUT_DIR "/frame-%lld-%lu.csv",
           (long long)esp_timer_get_time(),
           (unsigned long)frame->sequence);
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
  if (fprintf(file,
              "# LSM164X; raw signed words interpreted as centidegrees Celsius; calibration "
              "unverified\n"
              "# sequence=%lu,camera_ta_inferred_centi_c=%ld,width=%u,height=%u\n",
              (unsigned long)frame->sequence,
              (long)frame->ambient_centi_c,
              frame->width,
              frame->height) < 0) {
    err = ESP_FAIL;
    goto cleanup;
  }
  for (uint32_t y = 0; y < THERMAL_HEIGHT; y++) {
    for (uint32_t x = 0; x < THERMAL_WIDTH; x++) {
      if (fprintf(file,
                  "%s%ld",
                  x == 0 ? "" : ",",
                  (long)frame->pixels_centi_c[y * THERMAL_WIDTH + x]) < 0) {
        err = ESP_FAIL;
        goto cleanup;
      }
    }
    if (fputc('\n', file) == EOF) {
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

void tos_api_thermal_cancel_owner(void *owner) {
  if (owner == NULL || !host_local_rf_is_ready())
    return;
  while (!host_local_rf_lock(THERMAL_GATE_MS))
    vTaskDelay(pdMS_TO_TICKS(THERMAL_STOP_POLL_MS));
  if (s_owner == owner) {
    thermal_service_stop();
    // The worker owns only native buffers; it may drain after the app unloads.
    s_owner = NULL;
  }
  host_local_rf_unlock();
}

const tos_thermal_api_t tos_thermal_api_impl = {
    .start = start,
    .get = get,
    .stop = stop,
    .save = save,
};
