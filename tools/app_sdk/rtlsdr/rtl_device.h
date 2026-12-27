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


#ifndef RTL_DEVICE_H
#define RTL_DEVICE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RTL_DEVICE_CENTER_HZ 433920000U
#define RTL_DEVICE_RATE_HZ 1024000U
#define RTL_DEVICE_XTAL_HZ 28800000U
#define RTL_DEVICE_UNSUPPORTED (-2)
typedef int (*rtl_device_control_cb_t)(void *context, uint8_t type, uint16_t value, uint16_t index, uint8_t *data, uint16_t length);
typedef struct {
  rtl_device_control_cb_t control;
  void *context;
  int error;
  const char *stage;
} rtl_device_t;
int rtl_device_initialize(rtl_device_t *device);
#ifdef __cplusplus
}
#endif
#endif
