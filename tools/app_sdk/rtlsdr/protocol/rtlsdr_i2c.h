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


#ifndef RTLSDR_I2C_H
#define RTLSDR_I2C_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t rtlsdr_get_tuner_clock(void *device);
int rtlsdr_i2c_write_fn(void *device, uint8_t address, uint8_t *data, int length);
int rtlsdr_i2c_read_fn(void *device, uint8_t address, uint8_t *data, int length);
#ifdef __cplusplus
}
#endif
#endif
