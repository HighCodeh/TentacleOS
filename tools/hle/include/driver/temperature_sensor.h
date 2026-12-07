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

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct temperature_sensor_obj_t *temperature_sensor_handle_t;

typedef struct {
    int range_min;
    int range_max;
    int clk_src;
} temperature_sensor_config_t;

#define TEMPERATURE_SENSOR_CONFIG_DEFAULT(min, max) { .range_min = (min), .range_max = (max), .clk_src = 0 }

static inline esp_err_t temperature_sensor_install(const temperature_sensor_config_t *cfg,
                                                   temperature_sensor_handle_t *out) {
    (void)cfg; (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}
static inline esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t temperature_sensor_enable(temperature_sensor_handle_t h) { (void)h; return ESP_ERR_NOT_SUPPORTED; }
static inline esp_err_t temperature_sensor_disable(temperature_sensor_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t h, float *out) {
    (void)h; (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

#ifdef __cplusplus
}
#endif
