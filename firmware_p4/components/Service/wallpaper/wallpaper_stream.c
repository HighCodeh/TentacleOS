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

#include "wallpaper_stream.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sys_prio.h"
#define PATH_BYTES    256U
#define STACK_BYTES   4096U
#define COPY_LOCK_MS  10U
#define PAUSE_POLL_MS 50U
#define MS_PER_SECOND 1000U
#define PIXEL_BYTES   2U
static const char *TAG = "WALLPAPER_STREAM";
struct wallpaper_stream {
  char path[PATH_BYTES];
  SemaphoreHandle_t lock, done;
  atomic_bool stop, paused;
  uint16_t *front, *back;
  wallpaper_snapshot_t state;
};
static uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void worker(void *arg) {
  wallpaper_stream_t *stream = arg;
  esp_err_t error = ESP_FAIL;
  FILE *file = NULL;
  uint8_t *encoded = NULL;
  uint8_t header[WALLPAPER_HEADER_BYTES];
  wallpaper_info_t info;
  struct stat status;
  if (stat(stream->path, &status) != 0 || status.st_size <= WALLPAPER_HEADER_BYTES ||
      status.st_size > WALLPAPER_MAX_FILE_BYTES || !S_ISREG(status.st_mode))
    goto done;
  file = fopen(stream->path, "rb");
  if (file == NULL || fread(header, 1, sizeof(header), file) != sizeof(header) ||
      !wallpaper_codec_header(header, sizeof(header), &info))
    goto done;
  size_t pixels = (size_t)info.width * info.height;
  size_t bytes = pixels * PIXEL_BYTES;
  stream->front = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  stream->back = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  encoded = heap_caps_malloc(bytes + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (stream->front == NULL || stream->back == NULL || encoded == NULL) {
    error = ESP_ERR_NO_MEM;
    goto done;
  }
  xSemaphoreTake(stream->lock, portMAX_DELAY);
  stream->state.info = info;
  xSemaphoreGive(stream->lock);
  TickType_t deadline = xTaskGetTickCount();
  uint32_t frame = 0;
  bool has_frame = false;
  while (!atomic_load(&stream->stop)) {
    if ((atomic_load(&stream->paused) || info.frames == 1) && has_frame) {
      vTaskDelay(pdMS_TO_TICKS(PAUSE_POLL_MS));
      deadline = xTaskGetTickCount();
      continue;
    }
    uint8_t length[4];
    if (fread(length, 1, sizeof(length), file) != sizeof(length))
      goto done;
    uint32_t size = get32(length);
    if (size == 0 || size > bytes + 1 || fread(encoded, 1, size, file) != size ||
        !wallpaper_codec_frame(encoded, size, stream->back, pixels))
      goto done;
    xSemaphoreTake(stream->lock, portMAX_DELAY);
    uint16_t *old = stream->front;
    stream->front = stream->back;
    stream->back = old;
    ++stream->state.version;
    has_frame = true;
    stream->state.error = ESP_OK;
    xSemaphoreGive(stream->lock);
    if (++frame == info.frames) {
      if (ftell(file) != status.st_size || fseek(file, WALLPAPER_HEADER_BYTES, SEEK_SET) != 0)
        goto done;
      frame = 0;
    }
    xTaskDelayUntil(&deadline, pdMS_TO_TICKS(MS_PER_SECOND / info.fps));
  }
  error = ESP_OK;
done:
  if (file != NULL)
    fclose(file);
  free(encoded);
  if (error != ESP_OK) {
    ESP_LOGW(TAG, "Playback failed: %s", esp_err_to_name(error));
    xSemaphoreTake(stream->lock, portMAX_DELAY);
    stream->state.error = error;
    xSemaphoreGive(stream->lock);
  }
  xSemaphoreGive(stream->done);
  vTaskDelete(NULL);
}
esp_err_t wallpaper_stream_open(const char *path, wallpaper_stream_t **out) {
  if (path == NULL || out == NULL || strlen(path) >= PATH_BYTES)
    return ESP_ERR_INVALID_ARG;
  *out = NULL;
  wallpaper_stream_t *stream =
      heap_caps_calloc(1, sizeof(*stream), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (stream == NULL) {
    ESP_LOGE(TAG, "No memory for playback session");
    return ESP_ERR_NO_MEM;
  }
  memcpy(stream->path, path, strlen(path) + 1);
  stream->state.error = ESP_ERR_NOT_FINISHED;
  atomic_init(&stream->stop, false);
  atomic_init(&stream->paused, false);
  stream->lock = xSemaphoreCreateMutex();
  stream->done = xSemaphoreCreateBinary();
  if (stream->lock == NULL || stream->done == NULL)
    goto failed;
  if (xTaskCreatePinnedToCore(
          worker, "wallpaper", STACK_BYTES, stream, SYS_PRIO_BACKGROUND, NULL, SYS_CORE_UI) !=
      pdPASS)
    goto failed;
  *out = stream;
  return ESP_OK;
failed:
  ESP_LOGE(TAG, "Cannot start playback worker");
  if (stream->lock != NULL)
    vSemaphoreDelete(stream->lock);
  if (stream->done != NULL)
    vSemaphoreDelete(stream->done);
  free(stream);
  return ESP_ERR_NO_MEM;
}
esp_err_t wallpaper_stream_copy(wallpaper_stream_t *stream,
                                uint16_t *pixels,
                                size_t capacity,
                                wallpaper_snapshot_t *out) {
  if (stream == NULL || out == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!xSemaphoreTake(stream->lock, pdMS_TO_TICKS(COPY_LOCK_MS)))
    return ESP_ERR_TIMEOUT;
  *out = stream->state;
  esp_err_t error = out->error;
  size_t count = (size_t)out->info.width * out->info.height;
  if (error == ESP_OK && pixels != NULL) {
    if (capacity < count)
      error = ESP_ERR_INVALID_SIZE;
    else
      memcpy(pixels, stream->front, count * PIXEL_BYTES);
  }
  xSemaphoreGive(stream->lock);
  return error;
}
void wallpaper_stream_pause(wallpaper_stream_t *stream, bool paused) {
  if (stream != NULL)
    atomic_store(&stream->paused, paused);
}
void wallpaper_stream_close(wallpaper_stream_t *stream) {
  if (stream == NULL)
    return;
  atomic_store(&stream->stop, true);
  xSemaphoreTake(stream->done, portMAX_DELAY);
  free(stream->front);
  free(stream->back);
  vSemaphoreDelete(stream->lock);
  vSemaphoreDelete(stream->done);
  free(stream);
}
