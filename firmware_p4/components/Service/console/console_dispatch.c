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

#include "console_dispatch.h"

#include <stdatomic.h>

#include "esp_log.h"

static const char *TAG = "CONSOLE_DISPATCH";

static atomic_flag s_is_running = ATOMIC_FLAG_INIT;

esp_err_t __real_esp_console_run(const char *cmdline, int *cmd_ret);

esp_err_t __wrap_esp_console_run(const char *cmdline, int *cmd_ret) {
  if (atomic_flag_test_and_set_explicit(&s_is_running, memory_order_acquire)) {
    ESP_LOGD(TAG, "Console busy; command was not executed");
    return ESP_ERR_TIMEOUT;
  }

  esp_err_t error = __real_esp_console_run(cmdline, cmd_ret);
  atomic_flag_clear_explicit(&s_is_running, memory_order_release);
  return error;
}
