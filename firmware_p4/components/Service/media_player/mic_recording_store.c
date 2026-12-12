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

#include "mic_recording_store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"

#include "led_control.h"
#include "mic_recording_codec.h"
#include "power_manager.h"
#include "vfs_sdcard.h"

#define RECORDING_DIRECTORY      "/sdcard/recordings"
#define RECORDING_MAX_INDEX      999U
#define RECORDING_DIRECTORY_MODE 0777
#define RECORDING_FILE_MODE      0666

static const char *TAG = "MIC_RECORDING_STORE";

static esp_err_t write_all(int descriptor, const void *data, size_t bytes);

esp_err_t
mic_recording_store_save(const int16_t *pcm, size_t count, char *out_path, size_t path_capacity) {
  if (out_path != NULL && path_capacity != 0)
    out_path[0] = '\0';
  if (pcm == NULL || out_path == NULL || path_capacity < MIC_RECORDING_STORE_PATH_SIZE)
    return ESP_ERR_INVALID_ARG;
  uint8_t header[MIC_RECORDING_CODEC_WAV_HEADER_SIZE];
  esp_err_t error = mic_recording_codec_wav_header(header, sizeof(header), count);
  if (error != ESP_OK)
    return error;
  char path[MIC_RECORDING_STORE_PATH_SIZE] = {0};
  bool has_power = false, has_storage = false, has_file = false;
  int descriptor = -1;
  error = power_manager_no_sleep_acquire();
  if (error != ESP_OK)
    goto cleanup;
  has_power = true;
  if (!vfs_sdcard_try_acquire()) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  has_storage = true;
  if (mkdir(RECORDING_DIRECTORY, RECORDING_DIRECTORY_MODE) != 0 && errno != EEXIST) {
    error = ESP_FAIL;
    goto cleanup;
  }
  for (uint32_t index = 1; index <= RECORDING_MAX_INDEX; index++) {
    snprintf(path, sizeof(path), RECORDING_DIRECTORY "/rec_%03lu.wav", (unsigned long)index);
    descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, RECORDING_FILE_MODE);
    if (descriptor >= 0) {
      has_file = true;
      break;
    }
    if (errno != EEXIST) {
      error = ESP_FAIL;
      goto cleanup;
    }
  }
  if (descriptor < 0) {
    error = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }
  error = write_all(descriptor, header, sizeof(header));
  if (error == ESP_OK)
    error = write_all(descriptor, pcm, count * sizeof(*pcm));
  if (error == ESP_OK && fsync(descriptor) != 0)
    error = ESP_FAIL;
cleanup:
  if (descriptor >= 0 && close(descriptor) != 0)
    error = ESP_FAIL;
  if (has_file && error != ESP_OK && unlink(path) != 0)
    ESP_LOGW(TAG, "Incomplete recording could not be removed: %s", path);
  if (has_storage)
    vfs_sdcard_release();
  if (has_power)
    power_manager_no_sleep_release();
  if (error == ESP_OK) {
    memcpy(out_path, path, strlen(path) + 1);
    ESP_LOGI(TAG, "Recording saved: %s", path);
    led_signal_info();
  } else {
    ESP_LOGE(TAG, "Recording save failed: %s", esp_err_to_name(error));
    led_signal_error();
  }
  return error;
}

static esp_err_t write_all(int descriptor, const void *data, size_t bytes) {
  const uint8_t *cursor = data;
  while (bytes != 0) {
    ssize_t written = write(descriptor, cursor, bytes);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0 || (size_t)written > bytes)
      return ESP_FAIL;
    cursor += written;
    bytes -= (size_t)written;
  }
  return ESP_OK;
}
