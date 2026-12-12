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

#include "ota_audit.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "vfs_sdcard.h"
#include "ota_migration.h"

#define AUDIT_DIRECTORY      "/sdcard/update"
#define AUDIT_PREVIOUS       "/sdcard/update/ota-history.previous.jsonl"
#define AUDIT_MAX_BYTES      (64U * 1024U)
#define AUDIT_DETAIL_SIZE    256U
#define AUDIT_HASH_BYTES     32U
#define AUDIT_HASH_TEXT      (AUDIT_HASH_BYTES * 2U + 1U)
#define AUDIT_LOCK_MS        1000U
#define AUDIT_DIRECTORY_MODE 0775
#define AUDIT_US_PER_MS      1000

static const char *TAG = "OTA_AUDIT";
static StaticSemaphore_t s_mutex_storage;
static SemaphoreHandle_t s_mutex;
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;

static void escape_detail(const char *text, char *out, size_t capacity) {
  size_t written = 0;
  for (; text != NULL && *text && written + 2 < capacity; text++) {
    unsigned char ch = (unsigned char)*text;
    if (ch < ' ')
      ch = ' ';
    if (ch == '"' || ch == '\\')
      out[written++] = '\\';
    out[written++] = (char)ch;
  }
  out[written] = 0;
}

static void hash_text(const uint8_t *hash, char *out) {
  static const char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < AUDIT_HASH_BYTES; i++) {
    out[i * 2] = hex[hash[i] >> 4];
    out[i * 2 + 1] = hex[hash[i] & 15];
  }
  out[AUDIT_HASH_TEXT - 1] = 0;
}

esp_err_t ota_audit_record(
    const char *source, const char *chip, const char *event, esp_err_t result, const char *detail) {
  if (source == NULL || chip == NULL || event == NULL)
    return ESP_ERR_INVALID_ARG;
  if (!vfs_sdcard_is_mounted())
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&s_init_lock);
  if (s_mutex == NULL)
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_storage);
  portEXIT_CRITICAL(&s_init_lock);
  if (s_mutex == NULL || xSemaphoreTake(s_mutex, pdMS_TO_TICKS(AUDIT_LOCK_MS)) != pdTRUE)
    return ESP_ERR_TIMEOUT;
  FILE *file = NULL;
  esp_err_t error = ESP_FAIL;
  if (mkdir(AUDIT_DIRECTORY, AUDIT_DIRECTORY_MODE) != 0 && errno != EEXIST)
    goto cleanup;
  struct stat info;
  if (stat(OTA_AUDIT_PATH, &info) == 0 && info.st_size >= AUDIT_MAX_BYTES) {
    if (unlink(AUDIT_PREVIOUS) != 0 && errno != ENOENT)
      goto cleanup;
    if (rename(OTA_AUDIT_PATH, AUDIT_PREVIOUS) != 0)
      goto cleanup;
  }
  char escaped[AUDIT_DETAIL_SIZE], safe_source[AUDIT_DETAIL_SIZE], safe_event[AUDIT_DETAIL_SIZE];
  escape_detail(detail, escaped, sizeof(escaped));
  escape_detail(source, safe_source, sizeof(safe_source));
  escape_detail(event, safe_event, sizeof(safe_event));
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *boot = esp_ota_get_boot_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  esp_err_t state_error =
      running ? esp_ota_get_state_partition(running, &state) : ESP_ERR_NOT_FOUND;
  const esp_app_desc_t *app = esp_app_get_description();
  char hash[AUDIT_HASH_TEXT];
  hash_text(app->app_elf_sha256, hash);
  file = fopen(OTA_AUDIT_PATH, "ab");
  if (file == NULL)
    goto cleanup;
  // Partition fields always describe P4; chip identifies the operation being recorded.
  int count = fprintf(file,
                      "{\"time\":%lld,\"uptime_ms\":%lld,\"source\":\"%s\",\"chip\":\"%s\","
                      "\"event\":\"%s\",\"error\":%ld,\"detail\":\"%s\","
                      "\"p4_running\":%lu,\"p4_selected\":%lu,\"p4_state\":%u,"
                      "\"p4_state_error\":%ld,\"p4_elf_sha256\":\"%s\"}\n",
                      (long long)time(NULL),
                      (long long)(esp_timer_get_time() / AUDIT_US_PER_MS),
                      safe_source,
                      strcmp(chip, "c5") == 0 ? "c5" : "p4",
                      safe_event,
                      (long)result,
                      escaped,
                      running ? (unsigned long)running->address : 0UL,
                      boot ? (unsigned long)boot->address : 0UL,
                      (unsigned)state,
                      (long)state_error,
                      hash);
  if (count < 0 || fflush(file) != 0 || fsync(fileno(file)) != 0)
    goto cleanup;
  error = ESP_OK;
cleanup:
  if (file != NULL && fclose(file) != 0)
    error = ESP_FAIL;
  xSemaphoreGive(s_mutex);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Cannot persist OTA history: %s", esp_err_to_name(error));
  return error;
}

void ota_audit_boot(void) {
  (void)ota_audit_record("boot", "p4", "boot_observed", ESP_OK, "Actual running image");
  ota_recovery_state_t recovery;
  if (ota_migration_recovery_state(&recovery) == ESP_OK && recovery == OTA_RECOVERY_RESTORED)
    (void)ota_audit_record("boot",
                           "p4",
                           "layout_restored_observed",
                           ESP_OK,
                           "Recovery journal reports previous partition layout restored");
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *other = running ? esp_ota_get_next_update_partition(running) : NULL;
  esp_ota_img_states_t state;
  if (other != NULL && esp_ota_get_state_partition(other, &state) == ESP_OK &&
      (state == ESP_OTA_IMG_ABORTED || state == ESP_OTA_IMG_INVALID)) {
    char detail[AUDIT_DETAIL_SIZE];
    snprintf(detail,
             sizeof(detail),
             "Other slot %s at 0x%lx has retained state %u; may be an earlier attempt",
             other->label,
             (unsigned long)other->address,
             (unsigned)state);
    (void)ota_audit_record("boot", "p4", "rollback_state_observed", ESP_OK, detail);
  }
}
