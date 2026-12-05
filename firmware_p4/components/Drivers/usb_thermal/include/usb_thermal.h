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

#ifndef USB_THERMAL_H
#define USB_THERMAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USB_THERMAL_BLOCK_BYTES 512U
#define USB_THERMAL_VID         0x1A86U
#define USB_THERMAL_PID         0x7523U

typedef struct {
  bool is_connected, requires_restart;
  uint32_t generation, dropped, devices_seen, opens, packets, bytes;
  uint16_t vid, pid;
  esp_err_t open_error;
} usb_thermal_status_t;

/* One service worker owns lifecycle/read. Callbacks retain only native buffers. */
esp_err_t usb_thermal_start(void);
esp_err_t usb_thermal_poll(void);
size_t usb_thermal_read(uint8_t out_bytes[USB_THERMAL_BLOCK_BYTES], uint32_t *out_generation);
void usb_thermal_get_status(usb_thermal_status_t *out_status);
esp_err_t usb_thermal_stop(void);

#ifdef __cplusplus
}
#endif
#endif
