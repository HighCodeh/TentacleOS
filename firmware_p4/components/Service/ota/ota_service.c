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

#include "ota_service.h"
#include "ota_audit.h"
#include "ota_migration.h"
#include "spi_bridge.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

#include "cJSON.h"
#if __has_include("assets_contract.h")
#include "assets_contract.h"
#else
#define HIGHBOY_ASSETS_CONTRACT "unavailable"
#endif
#include "ota_version.h"
#include "power_manager.h"
#include "vfs_sdcard.h"
#include "storage_assets.h"
#include "ui_liveness.h"

static const char *TAG = "OTA_SERVICE";

#define OTA_CHUNK_SIZE       4096
#define VERSION_JSON_PATH    "config/OTA/firmware.json"
#define PROGRESS_MSG_SIZE    48
#define PROGRESS_WRITE_START 5
#define PROGRESS_WRITE_RANGE 85
#define PROGRESS_FINALIZE    92
#define PROGRESS_REBOOT      95

// Local OTA validation: the LVGL render beat (250 ms period) must advance over
// this window for the image to be confirmed. 3 s => ~12 ticks; require 4.
#define OTA_VALIDATE_LVGL_MS        3000
#define OTA_VALIDATE_LVGL_MIN_TICKS 4
#define ASSETS_CONTRACT_PREFIX      "HIGHBOY_ASSETS_CONTRACT:"

static _Atomic(ota_state_t) s_state = OTA_STATE_IDLE;
static atomic_flag s_is_updating = ATOMIC_FLAG_INIT;
static esp_ota_handle_t s_pending_handle;
static bool s_has_pending_handle;
static bool s_has_power_hold;
static const char s_assets_contract[] = ASSETS_CONTRACT_PREFIX HIGHBOY_ASSETS_CONTRACT;

const char *ota_get_current_version(void) {
  return FIRMWARE_VERSION;
}

ota_state_t ota_get_state(void) {
  return s_state;
}

void ota_sync_version_to_assets(void) {
  size_t size;
  uint8_t *json_data = storage_assets_load_file(VERSION_JSON_PATH, &size);
  if (json_data == NULL) {
    return;
  }

  cJSON *root = cJSON_ParseWithLength((const char *)json_data, size);
  free(json_data);
  if (root == NULL) {
    return;
  }

  cJSON *version = cJSON_GetObjectItem(root, "version");
  if (cJSON_IsString(version) && strcmp(version->valuestring, FIRMWARE_VERSION) != 0) {
    if (cJSON_SetValuestring(version, FIRMWARE_VERSION) == NULL) {
      ESP_LOGW(TAG, "Cannot allocate firmware version string");
      cJSON_Delete(root);
      return;
    }
    char *updated_json = cJSON_PrintUnformatted(root);
    if (updated_json != NULL) {
      esp_err_t error = storage_assets_write_file(VERSION_JSON_PATH, updated_json);
      if (error == ESP_OK)
        ESP_LOGI(TAG, "Updated firmware.json to v%s", FIRMWARE_VERSION);
      else
        ESP_LOGW(TAG, "Cannot sync firmware version: %s", esp_err_to_name(error));
      free(updated_json);
    }
  }

  cJSON_Delete(root);
}

bool ota_update_available(void) {
  if (!vfs_sdcard_is_mounted()) {
    return false;
  }

  struct stat st;
  return (stat(OTA_UPDATE_PATH, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0);
}

static esp_err_t cleanup_pending(void) {
  if (s_has_pending_handle) {
    esp_err_t error = esp_ota_abort(s_pending_handle);
    if (error != ESP_OK)
      return error;
    s_has_pending_handle = false;
  }
  if (s_has_power_hold) {
    esp_err_t error = power_manager_no_sleep_release();
    if (error != ESP_OK)
      return error;
    s_has_power_hold = false;
  }
  return ESP_OK;
}

esp_err_t ota_start_update(ota_progress_cb_t progress_cb) {
  if (atomic_flag_test_and_set(&s_is_updating))
    return ESP_ERR_INVALID_STATE;
  bool recovery_held = false;
  esp_err_t ret = ESP_OK;
  FILE *f = NULL;
  uint8_t *buffer = NULL;
  esp_ota_handle_t ota_handle = 0;
  bool ota_begun = false;
  ret = spi_bridge_maintenance_begin();
  if (ret != ESP_OK)
    goto cleanup;
  recovery_held = true;
  ret = cleanup_pending();
  if (ret != ESP_OK)
    goto cleanup;
  ret = power_manager_no_sleep_acquire();
  if (ret != ESP_OK)
    goto cleanup;
  s_has_power_hold = true;
  s_state = OTA_STATE_VALIDATING;

  if (!ota_update_available()) {
    ESP_LOGE(TAG, "No update file found at %s", OTA_UPDATE_PATH);
    ret = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }

  f = fopen(OTA_UPDATE_PATH, "rb");
  if (f == NULL) {
    ESP_LOGE(TAG, "Failed to open update file");
    ret = ESP_FAIL;
    goto cleanup;
  }

  if (fseek(f, 0, SEEK_END) != 0) {
    ret = ESP_FAIL;
    goto cleanup;
  }
  long file_size = ftell(f);
  if (fseek(f, 0, SEEK_SET) != 0) {
    ret = ESP_FAIL;
    goto cleanup;
  }

  if (file_size <= 0) {
    ESP_LOGE(TAG, "Invalid update file size");
    ret = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }

  ESP_LOGI(TAG, "Update file size: %ld bytes", file_size);

  // Validate partition
  s_state = OTA_STATE_VALIDATING;
  if (progress_cb != NULL) {
    progress_cb(0, "Validating update file...");
  }

  const esp_partition_t *update_partition = esp_ota_get_next_update_partition(NULL);
  if (update_partition == NULL) {
    ESP_LOGE(TAG, "No OTA partition available");
    ret = ESP_ERR_NOT_FOUND;
    goto cleanup;
  }

  const esp_partition_t *running = esp_ota_get_running_partition();
  if (running == NULL || running->address == update_partition->address) {
    ret = ESP_ERR_INVALID_STATE;
    goto cleanup;
  }

  if (file_size > (long)update_partition->size) {
    ESP_LOGE(TAG,
             "Update file (%ld) exceeds partition size (%ld)",
             file_size,
             (long)update_partition->size);
    ret = ESP_ERR_INVALID_SIZE;
    goto cleanup;
  }

  ESP_LOGI(TAG,
           "Writing to partition '%s' at offset 0x%lx",
           update_partition->label,
           (long)update_partition->address);

  buffer = malloc(OTA_CHUNK_SIZE);
  if (buffer == NULL) {
    ESP_LOGE(TAG, "Failed to allocate read buffer");
    ret = ESP_ERR_NO_MEM;
    goto cleanup;
  }

  // Begin OTA write
  s_state = OTA_STATE_WRITING;
  if (progress_cb != NULL) {
    progress_cb(PROGRESS_WRITE_START, "Starting OTA write...");
  }

  ret = esp_ota_begin(update_partition, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(ret));
    goto cleanup;
  }
  ota_begun = true;

  // Write in chunks
  long bytes_written = 0;
  int last_percent = 0;

  while (bytes_written < file_size) {
    size_t to_read = (file_size - bytes_written > OTA_CHUNK_SIZE)
                         ? OTA_CHUNK_SIZE
                         : (size_t)(file_size - bytes_written);

    size_t bytes_read = fread(buffer, 1, to_read, f);
    if (bytes_read != to_read || ferror(f)) {
      ESP_LOGE(TAG, "Failed to read from update file");
      ret = ESP_FAIL;
      goto cleanup;
    }

    ret = esp_ota_write(ota_handle, buffer, bytes_read);
    if (ret != ESP_OK) {
      ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(ret));
      goto cleanup;
    }

    bytes_written += bytes_read;

    int percent = PROGRESS_WRITE_START + (int)((bytes_written * PROGRESS_WRITE_RANGE) / file_size);
    if (percent != last_percent && progress_cb != NULL) {
      last_percent = percent;
      char msg[PROGRESS_MSG_SIZE];
      snprintf(msg, sizeof(msg), "Writing: %ld / %ld bytes", bytes_written, file_size);
      progress_cb(percent, msg);
    }

    vTaskDelay(1); // yield each chunk so the idle task runs and feeds the task WDT
  }

  ESP_LOGI(TAG, "OTA write complete (%ld bytes)", bytes_written);

  // Finalize
  if (progress_cb != NULL) {
    progress_cb(PROGRESS_FINALIZE, "Finalizing update...");
  }

  ret = esp_ota_end(ota_handle);
  ota_begun = false; // Already ended, don't abort in cleanup
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(ret));
    goto cleanup;
  }

  (void)ota_audit_record("installer", "p4", "image_written", ESP_OK, update_partition->label);
  ret = esp_ota_set_boot_partition(update_partition);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(ret));
    goto cleanup;
  }

  if (progress_cb != NULL) {
    progress_cb(PROGRESS_REBOOT, "Update complete. Rebooting...");
  }

  (void)ota_audit_record("installer", "p4", "partition_selected", ESP_OK, update_partition->label);
  ESP_LOGI(TAG, "OTA successful. Rebooting...");
  s_state = OTA_STATE_REBOOTING;

  free(buffer);
  fclose(f);
  if (remove(OTA_UPDATE_PATH) != 0)
    ESP_LOGW(TAG, "Updated image source could not be removed");
  esp_restart();

  return ESP_OK; // Never reached

cleanup:
  (void)ota_audit_record("installer", "p4", "installation_failed", ret, "Image not confirmed");
  s_state = OTA_STATE_ERROR;
  if (ota_begun) {
    s_pending_handle = ota_handle;
    s_has_pending_handle = true;
  }
  esp_err_t cleanup_error = cleanup_pending();
  if (cleanup_error != ESP_OK) {
    spi_bridge_recovery_disable();
    ESP_LOGE(TAG, "OTA cleanup retained: %s", esp_err_to_name(cleanup_error));
    ret = cleanup_error;
  }
  free(buffer);
  if (f != NULL) {
    fclose(f);
  }
  if (recovery_held)
    spi_bridge_maintenance_end();
  atomic_flag_clear(&s_is_updating);
  return ret;
}

// Local, mandatory health criteria for confirming a pending OTA image. Never
// gate on an optional peripheral (the old code gated on the C5 bridge, which is
// disabled on purpose, so every update rolled back forever). Must run AFTER
// kernel_init so the display, LVGL and assets are already up.
static bool ota_local_health_ok(void) {
  // The assets LittleFS must be mounted (icons/config/fonts). A new image that
  // cannot mount it is not healthy.
  if (!storage_assets_is_mounted()) {
    ESP_LOGE(TAG, "OTA validate: assets partition not mounted");
    return false;
  }

  // The LVGL renderer must be alive: its render-progress beat has to advance
  // over a window. A frozen renderer (deadlock, crash-on-draw) leaves it stuck.
  uint32_t beat_start = ui_render_beat();
  vTaskDelay(pdMS_TO_TICKS(OTA_VALIDATE_LVGL_MS));
  uint32_t advanced = ui_render_beat() - beat_start;
  if (advanced < OTA_VALIDATE_LVGL_MIN_TICKS) {
    ESP_LOGE(TAG, "OTA validate: LVGL renderer not advancing (%lu ticks)", (unsigned long)advanced);
    return false;
  }

  return true;
}

esp_err_t ota_post_boot_check(void) {
  ota_audit_boot();
  ESP_LOGI(TAG, "Assets contract: %s", s_assets_contract);
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (running == NULL) {
    ESP_LOGE(TAG, "Could not determine running partition");
    return ESP_FAIL;
  }

  ESP_LOGI(TAG, "Running from partition: %s (addr=0x%lx)", running->label, (long)running->address);

  esp_ota_img_states_t ota_state;
  esp_err_t ret = esp_ota_get_state_partition(running, &ota_state);

  if (ret != ESP_OK && ret != ESP_ERR_NOT_FOUND) {
    ESP_LOGE(TAG, "Cannot read OTA state: %s", esp_err_to_name(ret));
    return ret;
  }
  if (ret == ESP_ERR_NOT_FOUND || ota_state != ESP_OTA_IMG_PENDING_VERIFY) {
    ESP_LOGI(TAG, "Normal boot (no pending OTA verification)");
    ota_sync_version_to_assets(); // assets is mounted now (runs after kernel_init)
    return ESP_OK;
  }

  ESP_LOGW(TAG, "New firmware pending verification, checking local health...");

  if (!ota_local_health_ok()) {
    // Do NOT confirm: the bootloader rolls back to the previous good image on the
    // next reboot. This is the safety net for a broken update.
    (void)ota_audit_record("boot", "p4", "health_failed", ESP_FAIL, "Rollback on next boot");
    ESP_LOGE(TAG, "Local health check failed — NOT confirming; rollback on next reboot");
    return ESP_FAIL;
  }

  ret = esp_ota_mark_app_valid_cancel_rollback();
  if (ret != ESP_OK) {
    (void)ota_audit_record("boot", "p4", "confirmation_failed", ret, "mark_app_valid");
    ESP_LOGE(TAG, "OTA confirmation failed: %s", esp_err_to_name(ret));
    return ret;
  }
  ret = ota_migration_confirm();
  if (ret != ESP_OK) {
    (void)ota_audit_record("boot", "p4", "confirmation_failed", ret, "Migration journal");
    return ret;
  }
  (void)ota_audit_record("boot", "p4", "boot_confirmed", ESP_OK, FIRMWARE_VERSION);
  ESP_LOGI(TAG, "Firmware update confirmed: v%s", FIRMWARE_VERSION);
  ota_sync_version_to_assets();
  return ESP_OK;
}
