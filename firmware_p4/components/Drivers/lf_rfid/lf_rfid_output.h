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

#ifndef LF_RFID_OUTPUT_H
#define LF_RFID_OUTPUT_H

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// gpio_reset_pin() selects a pull-up. Prepare the low latch before changing the matrix.
static inline esp_err_t lf_rfid_output_restore_low(gpio_num_t pin) {
  esp_err_t level = gpio_set_level(pin, 0);
  esp_err_t pull = gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
  if (level != ESP_OK)
    return level;
  esp_err_t output = gpio_set_direction(pin, GPIO_MODE_OUTPUT);
  return pull != ESP_OK ? pull : output;
}

#ifdef __cplusplus
}
#endif

#endif
