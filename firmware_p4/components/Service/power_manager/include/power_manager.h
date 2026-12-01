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

#ifndef POWER_MANAGER_H
#define POWER_MANAGER_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// P4 keeps the boot CPU/memory clocks fixed; the idle coordinator opts into light sleep.
// Existing no_sleep leases pin the CPU to its configured maximum frequency.
// Calls remain no-ops when CONFIG_PM_ENABLE is disabled.

/** @brief Configure fixed CPU frequency with guarded initialization and retryable cleanup. */
void power_manager_init(void);
// Accumulated actual automatic light-sleep time reported by the SDK exit callback.
uint64_t power_manager_light_sleep_us(void);
#define POWER_MANAGER_SLEEP_RESULT_UNAVAILABLE INT32_MIN
#define POWER_MANAGER_SLEEP_LOCK_NAME_BYTES    16
typedef struct {
  uint64_t slept_us;
  uint32_t completed;
  uint32_t skipped;
  uint32_t rejected;
  esp_err_t last_error;
  uint32_t lock_samples;
  uint32_t blocked_samples;
  char last_lock[POWER_MANAGER_SLEEP_LOCK_NAME_BYTES];
} power_manager_sleep_stats_t;
power_manager_sleep_stats_t power_manager_get_sleep_stats(void);
// Task-only, outside SPI/UI locks and SDK sleep callbacks.
void power_manager_sample_sleep_locks(void);
// Serialized sleep-policy caller; deep admission rejects new resource leases.
bool power_manager_is_idle(void);
esp_err_t power_manager_set_light_sleep(bool enabled);
esp_err_t power_manager_suspend_begin(void);
void power_manager_suspend_cancel(void);

void power_manager_set_saver(bool enabled);
void power_manager_set_display_asleep(bool asleep);
uint8_t power_manager_companion_state(void);

/**
 * @brief Pin the CPU at maximum frequency for an active resource.
 * Every successful acquire needs a matching release; held leases prevent light sleep.
 */
esp_err_t power_manager_no_sleep_acquire(void);

/** @brief Release one CPU-frequency hold taken with power_manager_no_sleep_acquire. */
esp_err_t power_manager_no_sleep_release(void);

// External USB power keeps maximum frequency until the USB bus is suspended.
// Disabling Battery saver also retains maximum frequency.

/** @brief Report external power (USB/charger VBUS) presence. Idempotent. */
void power_manager_set_external_power(bool present);

/** @brief Report USB bus suspend state from tud_suspend/tud_resume (and treated
 *         as suspended on umount). A suspended host drops the plugged-in hold. */
void power_manager_set_usb_suspended(bool suspended);

/** @brief True while external power (VBUS) is present; for battery-vs-plugged
 *         policy decisions. */
bool power_manager_external_power(void);

#ifdef __cplusplus
}
#endif

#endif // POWER_MANAGER_H
