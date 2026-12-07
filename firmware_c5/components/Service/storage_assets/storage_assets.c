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

#include "storage_assets.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_littlefs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "ota_migration.h"

#define ASSETS_WRITE_PATH_SIZE 160

static const char *TAG = "STORAGE_ASSETS";

#define ASSETS_MOUNT_POINT     "/assets"
#define ASSETS_PARTITION_LABEL "assets"

static bool s_is_initialized = false;

static void
list_directory_recursive(const char *path, const char *prefix, int *file_count, int *dir_count) {
  DIR *dir = opendir(path);
  if (dir == NULL) {
    return;
  }

  struct dirent *entry;

  while ((entry = readdir(dir)) != NULL) {
    // Skip . and ..
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char filepath[512];
    int len = snprintf(filepath, sizeof(filepath), "%s/%s", path, entry->d_name);
    if (len >= sizeof(filepath)) {
      ESP_LOGW(TAG, "%s[SKIP] %s (path too long)", prefix, entry->d_name);
      continue;
    }

    struct stat st;
    if (stat(filepath, &st) == 0) {
      if (S_ISDIR(st.st_mode)) {
        (*dir_count)++;
        ESP_LOGI(TAG, "%s[DIR] %s/", prefix, entry->d_name);

        // Recursive call for subdirectories
        char new_prefix[128];
        snprintf(new_prefix, sizeof(new_prefix), "%s  ", prefix);
        list_directory_recursive(filepath, new_prefix, file_count, dir_count);
      } else if (S_ISREG(st.st_mode)) {
        (*file_count)++;
        ESP_LOGI(TAG, "%s[%d] %s (%ld bytes)", prefix, *file_count, entry->d_name, st.st_size);
      }
    }
  }

  closedir(dir);
}

static void storage_assets_list_files(void) {
  ESP_LOGI(TAG, "=== Files in assets partition ===");

  int file_count = 0;
  int dir_count = 0;

  list_directory_recursive(ASSETS_MOUNT_POINT, "  ", &file_count, &dir_count);

  if (file_count == 0 && dir_count == 0) {
    ESP_LOGW(TAG, "  (empty - partition has no files!)");
    ESP_LOGW(TAG, "  Make sure to flash the assets partition:");
    ESP_LOGW(TAG, "  > idf.py -B build_highboy -p PORT assets-flash");
  } else {
    ESP_LOGI(TAG, "Total: %d file(s), %d dir(s)", file_count, dir_count);
  }
  ESP_LOGI(TAG, "================================");
}

esp_err_t storage_assets_init(void) {
  if (s_is_initialized) {
    ESP_LOGW(TAG, "Already initialized");
    return ESP_OK;
  }

  ESP_LOGI(TAG, "Initializing LittleFS for assets partition");

  ota_recovery_state_t recovery_state;
  esp_err_t recovery_error = ota_migration_recovery_state(&recovery_state);
  if (recovery_error != ESP_OK)
    return recovery_error;
  bool is_trial = recovery_state == OTA_RECOVERY_TESTING;
  esp_vfs_littlefs_conf_t conf = {
      .base_path = ASSETS_MOUNT_POINT,
      .partition_label = ASSETS_PARTITION_LABEL,
      .format_if_mount_failed = !is_trial,
      .dont_mount = false,
  };

  esp_err_t ret = esp_vfs_littlefs_register(&conf);

  if (ret != ESP_OK) {
    if (ret == ESP_FAIL) {
      ESP_LOGE(TAG, "Failed to mount or format filesystem");
    } else if (ret == ESP_ERR_NOT_FOUND) {
      ESP_LOGE(TAG, "Partition '%s' not found", ASSETS_PARTITION_LABEL);
    } else {
      ESP_LOGE(TAG, "Failed to initialize LittleFS: %s", esp_err_to_name(ret));
    }
    if (is_trial) {
      ESP_LOGE(TAG, "Preserved assets failed to mount; rolling back migration without formatting");
      esp_restart();
    }
    return ret;
  }

  size_t total = 0, used = 0;
  ret = esp_littlefs_info(ASSETS_PARTITION_LABEL, &total, &used);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to get partition info: %s", esp_err_to_name(ret));
    esp_vfs_littlefs_unregister(ASSETS_PARTITION_LABEL);
    if (is_trial)
      esp_restart();
    return ret;
  }

  s_is_initialized = true;
  ESP_LOGI(TAG, "Assets ready at %s", ASSETS_MOUNT_POINT);
  ESP_LOGI(TAG, "Partition size: %d bytes, used: %d bytes", total, used);

  // List files in the partition
  storage_assets_list_files();

  return ESP_OK;
}

esp_err_t storage_assets_deinit(void) {
  if (!s_is_initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  ESP_LOGI(TAG, "Deinitializing assets partition");

  esp_err_t ret = esp_vfs_littlefs_unregister(ASSETS_PARTITION_LABEL);
  if (ret == ESP_OK) {
    s_is_initialized = false;
  }

  return ret;
}

bool storage_assets_is_mounted(void) {
  return s_is_initialized;
}

esp_err_t storage_assets_get_file_size(const char *filename, size_t *out_size) {
  if (!s_is_initialized) {
    ESP_LOGE(TAG, "Assets not initialized");
    return ESP_ERR_INVALID_STATE;
  }

  if (filename == NULL || out_size == NULL) {
    ESP_LOGE(TAG, "Invalid parameters");
    return ESP_ERR_INVALID_ARG;
  }

  char filepath[128];
  snprintf(filepath, sizeof(filepath), "%s/%s", ASSETS_MOUNT_POINT, filename);

  FILE *f = fopen(filepath, "rb");
  if (f == NULL) {
    ESP_LOGE(TAG, "Failed to open file: %s", filepath);
    return ESP_ERR_NOT_FOUND;
  }

  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fclose(f);

  if (size < 0) {
    ESP_LOGE(TAG, "Failed to get file size");
    return ESP_FAIL;
  }

  *out_size = (size_t)size;
  return ESP_OK;
}

esp_err_t
storage_assets_read_file(const char *filename, uint8_t *buffer, size_t size, size_t *out_read) {
  if (!s_is_initialized) {
    ESP_LOGE(TAG, "Assets not initialized");
    return ESP_ERR_INVALID_STATE;
  }

  if (filename == NULL || buffer == NULL || size == 0) {
    ESP_LOGE(TAG, "Invalid parameters");
    return ESP_ERR_INVALID_ARG;
  }

  char filepath[128];
  snprintf(filepath, sizeof(filepath), "%s/%s", ASSETS_MOUNT_POINT, filename);

  FILE *f = fopen(filepath, "rb");
  if (f == NULL) {
    ESP_LOGE(TAG, "Failed to open file: %s", filepath);
    return ESP_ERR_NOT_FOUND;
  }

  size_t bytes_read = fread(buffer, 1, size, f);
  fclose(f);

  if (out_read != NULL) {
    *out_read = bytes_read;
  }

  ESP_LOGI(TAG, "Read %d bytes from %s", bytes_read, filename);
  return ESP_OK;
}

uint8_t *storage_assets_load_file(const char *filename, size_t *out_size) {
  if (out_size != NULL)
    *out_size = 0;
  if (!s_is_initialized) {
    ESP_LOGE(TAG, "Assets not initialized");
    return NULL;
  }

  size_t file_size;
  esp_err_t ret = storage_assets_get_file_size(filename, &file_size);
  if (ret != ESP_OK) {
    return NULL;
  }
  if (file_size == SIZE_MAX) {
    ESP_LOGE(TAG, "File too large to load: %s", filename);
    return NULL;
  }

  uint8_t *buffer = heap_caps_malloc(file_size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Failed to allocate %zu bytes in PSRAM for %s", file_size + 1, filename);
    goto cleanup;
  }

  if (file_size > 0) {
    size_t bytes_read = 0;
    ret = storage_assets_read_file(filename, buffer, file_size, &bytes_read);
    if (ret != ESP_OK || bytes_read != file_size) {
      ESP_LOGE(TAG, "Failed to read complete file");
      goto cleanup;
    }
  }
  buffer[file_size] = '\0';

  if (out_size != NULL) {
    *out_size = file_size;
  }

  ESP_LOGI(TAG, "Loaded %s (%zu bytes)", filename, file_size);
  return buffer;

cleanup:
  free(buffer);
  return NULL;
}

const char *storage_assets_get_mount_point(void) {
  return ASSETS_MOUNT_POINT;
}

void storage_assets_print_info(void) {
  if (!s_is_initialized) {
    ESP_LOGW(TAG, "Assets not initialized");
    return;
  }

  size_t total = 0, used = 0;
  esp_err_t ret = esp_littlefs_info(ASSETS_PARTITION_LABEL, &total, &used);

  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "Failed to get partition info: %s", esp_err_to_name(ret));
    return;
  }

  ESP_LOGI(TAG, "=== Assets Partition Info ===");
  ESP_LOGI(TAG, "Mount point: %s", ASSETS_MOUNT_POINT);
  ESP_LOGI(TAG, "Partition: %s", ASSETS_PARTITION_LABEL);
  ESP_LOGI(TAG, "Total size: %d bytes (%.2f KB)", total, total / 1024.0);
  ESP_LOGI(TAG, "Used: %d bytes (%.2f KB)", used, used / 1024.0);
  ESP_LOGI(TAG, "Free: %d bytes (%.2f KB)", total - used, (total - used) / 1024.0);
  ESP_LOGI(TAG, "Usage: %.1f%%", (used * 100.0) / total);
}

esp_err_t storage_assets_write_file(const char *filename, const char *data) {
  if (!s_is_initialized)
    return ESP_ERR_INVALID_STATE;
  if (filename == NULL || data == NULL)
    return ESP_ERR_INVALID_ARG;
  char filepath[ASSETS_WRITE_PATH_SIZE];
  char temporary[ASSETS_WRITE_PATH_SIZE];
  int length = snprintf(filepath, sizeof(filepath), "%s/%s", ASSETS_MOUNT_POINT, filename);
  if (length < 0 || (size_t)length >= sizeof(filepath))
    return ESP_ERR_INVALID_SIZE;
  length = snprintf(temporary, sizeof(temporary), "%s.tmp", filepath);
  if (length < 0 || (size_t)length >= sizeof(temporary))
    return ESP_ERR_INVALID_SIZE;
  FILE *file = fopen(temporary, "w");
  if (file == NULL)
    return ESP_FAIL;
  size_t size = strlen(data);
  bool is_written = fwrite(data, 1, size, file) == size;
  bool is_flushed = fflush(file) == 0;
  bool is_closed = fclose(file) == 0;
  if (!is_written || !is_flushed || !is_closed || rename(temporary, filepath) != 0) {
    (void)remove(temporary);
    ESP_LOGE(TAG, "Configuration write failed: %s", filename);
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "File %s updated in assets partition", filename);
  return ESP_OK;
}
