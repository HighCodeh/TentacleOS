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

#include "power_manager.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include "spi_protocol.h"

#include "sdkconfig.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#if CONFIG_PM_ENABLE
#include "esp_pm.h"
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
#include "esp_private/esp_sleep_internal.h"
#endif
#endif

#define PM_FREQ_MHZ           CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ
#define PM_SLEEP_MIN_FREQ_MHZ 100
#define PM_LOCK_LINE_BYTES    160
#define PM_LOCK_TYPE_BYTES    16

#if CONFIG_PM_ENABLE
typedef struct {
  char line[PM_LOCK_LINE_BYTES];
  size_t used;
  bool overflow;
  char first_lock[POWER_MANAGER_SLEEP_LOCK_NAME_BYTES];
} power_manager_lock_probe_t;
#endif

static const char *TAG = "POWER_MGR";
static portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool s_saver_enabled = true;
static atomic_bool s_display_asleep;
static bool s_external_power;
static bool s_usb_suspended;
static power_manager_sleep_stats_t s_sleep_stats;
static portMUX_TYPE s_sleep_stats_lock = portMUX_INITIALIZER_UNLOCKED;
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
static bool s_sleep_callback_registered;
static esp_sleep_context_t s_sleep_context;

#endif
#if CONFIG_PM_ENABLE
static bool s_usb_hold;
static bool s_is_initializing;
static esp_pm_lock_handle_t s_no_sleep_lock;
static esp_pm_lock_handle_t s_pending_lock;
static bool s_pending_held;
static uint32_t s_client_holds;
static bool s_is_suspending;
#endif

#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
static esp_err_t sleep_enter(int64_t sleep_time_us, void *arg) {
  (void)sleep_time_us;
  (void)arg;
  s_sleep_context.sleep_request_result = POWER_MANAGER_SLEEP_RESULT_UNAVAILABLE;
  return ESP_OK;
}

static esp_err_t sleep_exit(int64_t sleep_time_us, void *arg) {
  (void)arg;
  portENTER_CRITICAL(&s_sleep_stats_lock);
  if (sleep_time_us <= 0) {
    s_sleep_stats.skipped++;
  } else if (s_sleep_context.sleep_request_result == ESP_OK) {
    s_sleep_stats.slept_us += (uint64_t)sleep_time_us;
    s_sleep_stats.completed++;
  } else {
    s_sleep_stats.rejected++;
    s_sleep_stats.last_error = s_sleep_context.sleep_request_result;
  }
  portEXIT_CRITICAL(&s_sleep_stats_lock);
  return ESP_OK;
}
#endif

uint64_t power_manager_light_sleep_us(void) {
  portENTER_CRITICAL(&s_sleep_stats_lock);
  uint64_t total = s_sleep_stats.slept_us;
  portEXIT_CRITICAL(&s_sleep_stats_lock);
  return total;
}

power_manager_sleep_stats_t power_manager_get_sleep_stats(void) {
  portENTER_CRITICAL(&s_sleep_stats_lock);
  power_manager_sleep_stats_t stats = s_sleep_stats;
  portEXIT_CRITICAL(&s_sleep_stats_lock);
  return stats;
}
#if CONFIG_PM_ENABLE
static void parse_lock_line(power_manager_lock_probe_t *probe) {
  char name[POWER_MANAGER_SLEEP_LOCK_NAME_BYTES] = {0};
  char type[PM_LOCK_TYPE_BYTES];
  int arg;
  unsigned active;
  probe->line[probe->used] = '\0';
  if (!probe->overflow && probe->first_lock[0] == '\0' &&
      sscanf(probe->line, "%15s %15s %d %u", name, type, &arg, &active) == 4 && active != 0 &&
      strcmp(name, "rtos0") != 0 && strcmp(name, "rtos1") != 0 &&
      (strcmp(type, "CPU_FREQ_MAX") == 0 || strcmp(type, "APB_FREQ_MAX") == 0 ||
       strcmp(type, "NO_LIGHT_SLEEP") == 0))
    memcpy(probe->first_lock, name, sizeof(probe->first_lock));
  probe->used = 0;
  probe->overflow = false;
}

static int write_lock_probe(void *cookie, const char *data, int size) {
  power_manager_lock_probe_t *probe = cookie;
  for (int i = 0; i < size; ++i) {
    if (data[i] == '\n')
      parse_lock_line(probe);
    else if (probe->used < sizeof(probe->line) - 1)
      probe->line[probe->used++] = data[i];
    else
      probe->overflow = true;
  }
  return size;
}
#endif

void power_manager_sample_sleep_locks(void) {
#if CONFIG_PM_ENABLE
  power_manager_lock_probe_t probe = {0};
  FILE *stream = funopen(&probe, NULL, write_lock_probe, NULL, NULL);
  if (stream == NULL) {
    ESP_LOGE(TAG, "Sleep lock diagnostic stream allocation failed");
    return;
  }
  // The SDK dump is consumed in RAM; sampling never transmits UART data.
  if (setvbuf(stream, NULL, _IONBF, 0) != 0) {
    fclose(stream);
    return;
  }
  esp_err_t result = esp_pm_dump_locks(stream);
  int close_result = fclose(stream);
  if (result != ESP_OK || close_result != 0)
    return;
  portENTER_CRITICAL(&s_sleep_stats_lock);
  s_sleep_stats.lock_samples++;
  if (probe.first_lock[0] != '\0') {
    s_sleep_stats.blocked_samples++;
    memcpy(s_sleep_stats.last_lock, probe.first_lock, sizeof(s_sleep_stats.last_lock));
  }
  portEXIT_CRITICAL(&s_sleep_stats_lock);
#endif
}

static esp_err_t update_usb_hold(void) {
#if CONFIG_PM_ENABLE
  if (s_no_sleep_lock == NULL)
    return ESP_OK;
  bool want = (s_external_power && !s_usb_suspended) || !atomic_load(&s_saver_enabled);
  if (want == s_usb_hold)
    return ESP_OK;
  esp_err_t error =
      want ? esp_pm_lock_acquire(s_no_sleep_lock) : esp_pm_lock_release(s_no_sleep_lock);
  if (error == ESP_OK)
    s_usb_hold = want;
  return error;
#else
  return ESP_OK;
#endif
}

void power_manager_set_external_power(bool present) {
  portENTER_CRITICAL(&s_state_lock);
  s_external_power = present;
  esp_err_t error = update_usb_hold();
  portEXIT_CRITICAL(&s_state_lock);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "External-power hold update failed: %s", esp_err_to_name(error));
}

void power_manager_set_usb_suspended(bool suspended) {
  portENTER_CRITICAL(&s_state_lock);
  s_usb_suspended = suspended;
  esp_err_t error = update_usb_hold();
  portEXIT_CRITICAL(&s_state_lock);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "USB hold update failed: %s", esp_err_to_name(error));
}

bool power_manager_external_power(void) {
  portENTER_CRITICAL(&s_state_lock);
  bool present = s_external_power;
  portEXIT_CRITICAL(&s_state_lock);
  return present;
}

#if CONFIG_PM_ENABLE
static esp_err_t cleanup_pending(void) {
  if (s_pending_lock == NULL)
    return ESP_OK;
  if (s_pending_held) {
    esp_err_t error = esp_pm_lock_release(s_pending_lock);
    if (error != ESP_OK)
      return error;
    s_pending_held = false;
  }
  esp_err_t error = esp_pm_lock_delete(s_pending_lock);
  if (error == ESP_OK)
    s_pending_lock = NULL;
  return error;
}
#endif

void power_manager_set_saver(bool enabled) {
  portENTER_CRITICAL(&s_state_lock);
  atomic_store(&s_saver_enabled, enabled);
  esp_err_t error = update_usb_hold();
  portEXIT_CRITICAL(&s_state_lock);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Saver frequency hold update failed: %s", esp_err_to_name(error));
}

void power_manager_set_display_asleep(bool asleep) {
  atomic_store(&s_display_asleep, asleep);
}

uint8_t power_manager_companion_state(void) {
  if (!atomic_load(&s_saver_enabled))
    return SPI_POWER_ACTIVE;
  return atomic_load(&s_display_asleep) ? SPI_POWER_SLEEP : SPI_POWER_IDLE;
}

void power_manager_init(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  if (s_no_sleep_lock != NULL || s_is_initializing) {
    portEXIT_CRITICAL(&s_state_lock);
    return;
  }
  s_is_initializing = true;
  portEXIT_CRITICAL(&s_state_lock);

  esp_err_t error = cleanup_pending();
  if (error != ESP_OK)
    goto cleanup;
  error = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "active_cpu", &s_pending_lock);
  if (error != ESP_OK)
    goto cleanup;
  error = esp_pm_lock_acquire(s_pending_lock);
  if (error != ESP_OK)
    goto cleanup;
  s_pending_held = true;
  const esp_pm_config_t config = {
      .max_freq_mhz = PM_FREQ_MHZ, .min_freq_mhz = PM_FREQ_MHZ, .light_sleep_enable = false};
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
  if (!s_sleep_callback_registered) {
    esp_pm_sleep_cbs_register_config_t callbacks = {.enter_cb = sleep_enter, .exit_cb = sleep_exit};
    error = esp_pm_light_sleep_register_cbs(&callbacks);
    if (error != ESP_OK)
      goto cleanup;
    esp_sleep_set_sleep_context(&s_sleep_context);
    s_sleep_callback_registered = true;
  }
#endif
  error = esp_pm_configure(&config);
  if (error != ESP_OK)
    goto cleanup;

  portENTER_CRITICAL(&s_state_lock);
  s_no_sleep_lock = s_pending_lock;
  s_pending_lock = NULL;
  s_pending_held = false;
  s_usb_hold = true;
  error = update_usb_hold();
  s_is_initializing = false;
  portEXIT_CRITICAL(&s_state_lock);
  if (error != ESP_OK)
    ESP_LOGW(TAG, "Initial wake hold retained: %s", esp_err_to_name(error));
  ESP_LOGI(TAG, "Power manager: CPU %d MHz, light sleep off", PM_FREQ_MHZ);
  return;
cleanup:
  if (s_pending_lock != NULL) {
    esp_err_t cleanup_error = cleanup_pending();
    if (cleanup_error != ESP_OK)
      ESP_LOGE(TAG, "Power initialization cleanup retained: %s", esp_err_to_name(cleanup_error));
  }
  portENTER_CRITICAL(&s_state_lock);
  s_is_initializing = false;
  portEXIT_CRITICAL(&s_state_lock);
  ESP_LOGE(TAG, "Power initialization failed: %s", esp_err_to_name(error));
#endif
}

esp_err_t power_manager_no_sleep_acquire(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (s_no_sleep_lock != NULL && !s_is_suspending && s_client_holds != UINT32_MAX) {
    error = esp_pm_lock_acquire(s_no_sleep_lock);
    if (error == ESP_OK)
      s_client_holds++;
  }
  portEXIT_CRITICAL(&s_state_lock);
  return error;
#else
  return ESP_OK;
#endif
}

esp_err_t power_manager_no_sleep_release(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  esp_err_t error = ESP_ERR_INVALID_STATE;
  if (s_no_sleep_lock != NULL && s_client_holds != 0) {
    error = esp_pm_lock_release(s_no_sleep_lock);
    if (error == ESP_OK)
      s_client_holds--;
  }
  portEXIT_CRITICAL(&s_state_lock);
  return error;
#else
  return ESP_OK;
#endif
}

bool power_manager_is_idle(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  bool idle = s_no_sleep_lock != NULL && s_client_holds == 0 && !s_external_power &&
              !s_is_suspending && atomic_load(&s_saver_enabled);
  portEXIT_CRITICAL(&s_state_lock);
  return idle;
#else
  return false;
#endif
}

esp_err_t power_manager_set_light_sleep(bool enabled) {
#if CONFIG_PM_ENABLE
  const esp_pm_config_t config = {
      .max_freq_mhz = PM_FREQ_MHZ,
      .min_freq_mhz = enabled ? PM_SLEEP_MIN_FREQ_MHZ : PM_FREQ_MHZ,
      .light_sleep_enable = enabled,
  };
  return esp_pm_configure(&config);
#else
  return enabled ? ESP_ERR_NOT_SUPPORTED : ESP_OK;
#endif
}

esp_err_t power_manager_suspend_begin(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  bool idle = s_no_sleep_lock != NULL && s_client_holds == 0 && !s_external_power &&
              !s_is_suspending && atomic_load(&s_saver_enabled);
  if (idle)
    s_is_suspending = true;
  portEXIT_CRITICAL(&s_state_lock);
  return idle ? ESP_OK : ESP_ERR_INVALID_STATE;
#else
  return ESP_ERR_NOT_SUPPORTED;
#endif
}

void power_manager_suspend_cancel(void) {
#if CONFIG_PM_ENABLE
  portENTER_CRITICAL(&s_state_lock);
  s_is_suspending = false;
  portEXIT_CRITICAL(&s_state_lock);
#endif
}
