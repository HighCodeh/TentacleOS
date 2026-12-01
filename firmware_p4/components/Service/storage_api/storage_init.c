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

#include "storage_init.h"

#include <string.h>

#include "esp_log.h"
#include "led_control.h"

#include "vfs_config.h"
#include "vfs_core.h"
#include "vfs_sdcard.h"

static const char *TAG = "STORAGE_INIT";

#define HEALTH_CHECK_FILE ".health_check"
#define HEALTH_CHECK_DATA "OK"
#define HEALTH_CHECK_LEN  2
#define HEALTH_READ_BUF   10

// These are implemented by the auto-generated VFS backend glue
extern esp_err_t vfs_init_auto(void);
extern esp_err_t vfs_deinit_auto(void);
extern bool vfs_is_mounted_auto(void);
extern void vfs_print_info(void);

static bool s_is_initialized = false;

esp_err_t storage_init(void) {
  if (s_is_initialized) {
    ESP_LOGW(TAG, "Already initialized");
    return ESP_OK;
  }

  ESP_LOGI(TAG, "Initializing %s", VFS_BACKEND_NAME);

  esp_err_t ret = vfs_init_auto();
  if (ret == ESP_OK) {
    s_is_initialized = true;
    ESP_LOGI(TAG, "Storage ready at %s", VFS_MOUNT_POINT);
  } else {
    ESP_LOGE(TAG, "Initialization failed: %s", esp_err_to_name(ret));
  }

  return ret;
}

esp_err_t storage_init_custom(uint8_t max_files, bool is_format_on_fail) {
  (void)max_files;
  (void)is_format_on_fail;
  ESP_LOGW(TAG, "Custom initialization not yet implemented, using defaults");
  return storage_init();
}

esp_err_t storage_deinit(void) {
  if (!s_is_initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  ESP_LOGI(TAG, "Deinitializing storage");

  esp_err_t ret = vfs_deinit_auto();
  if (ret == ESP_OK) {
    s_is_initialized = false;
  }

  return ret;
}

bool storage_is_mounted(void) {
  return s_is_initialized && vfs_is_mounted_auto();
}

esp_err_t storage_remount(void) {
  ESP_LOGI(TAG, "Remounting storage");

  if (s_is_initialized) {
    esp_err_t ret = storage_deinit();
    if (ret != ESP_OK) {
      return ret;
    }
  }

  return storage_init();
}

static esp_err_t probe_file(const char *path) {
  vfs_fd_t fd = vfs_open(path, VFS_O_WRONLY | VFS_O_CREAT | VFS_O_TRUNC, 0644);
  if (fd == VFS_INVALID_FD)
    return ESP_FAIL;
  bool is_written = vfs_write(fd, HEALTH_CHECK_DATA, HEALTH_CHECK_LEN) == HEALTH_CHECK_LEN;
  esp_err_t sync_result = vfs_fsync(fd);
  esp_err_t close_result = vfs_close(fd);
  if (!is_written || sync_result != ESP_OK || close_result != ESP_OK) {
    ESP_LOGE(TAG, "Health probe write/sync/close failed");
    return ESP_FAIL;
  }

  fd = vfs_open(path, VFS_O_RDONLY, 0);
  if (fd == VFS_INVALID_FD)
    return ESP_FAIL;
  char buffer[HEALTH_READ_BUF];
  ssize_t bytes_read = vfs_read(fd, buffer, sizeof(buffer));
  close_result = vfs_close(fd);
  if (bytes_read != HEALTH_CHECK_LEN || close_result != ESP_OK ||
      memcmp(buffer, HEALTH_CHECK_DATA, HEALTH_CHECK_LEN) != 0) {
    ESP_LOGE(TAG, "Health probe readback/close failed");
    return ESP_FAIL;
  }
  return vfs_unlink(path);
}

static esp_err_t check_health(void) {
  if (!storage_is_mounted())
    return ESP_ERR_INVALID_STATE;

  char full_path[VFS_MAX_PATH];
  snprintf(full_path, sizeof(full_path), "%s/%s", VFS_MOUNT_POINT, HEALTH_CHECK_FILE);
  esp_err_t result = probe_file(full_path);
  if (result != ESP_OK) {
    // Only this reserved diagnostic file may be removed; never repair user files here.
    if (vfs_unlink(full_path) != ESP_OK) {
      ESP_LOGE(TAG, "Health check failed; cannot remove diagnostic file");
      return ESP_FAIL;
    }
    result = probe_file(full_path);
    if (result != ESP_OK) {
      ESP_LOGE(TAG, "Health check failed after one diagnostic-file recreation");
      return ESP_FAIL;
    }
    ESP_LOGW(TAG, "Health check passed after recreating diagnostic file; filesystem not repaired");
    led_signal_warning();
    return ESP_OK;
  }
  ESP_LOGI(TAG, "Health check passed");
  return ESP_OK;
}

esp_err_t storage_check_health(void) {
#ifdef VFS_USE_SD_CARD
  if (!vfs_sdcard_try_acquire())
    return ESP_ERR_INVALID_STATE;
#endif
  esp_err_t ret = check_health();
#ifdef VFS_USE_SD_CARD
  vfs_sdcard_release();
#endif
  return ret;
}

const char *storage_get_mount_point(void) {
  return VFS_MOUNT_POINT;
}

const char *storage_get_backend_name(void) {
  return VFS_BACKEND_NAME;
}

void storage_print_info(void) {
  vfs_print_info();
}
