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

#ifndef USB_GPS_H
#define USB_GPS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define USB_GPS_BLOCK_BYTES 512U
typedef struct {
  bool connected;
  uint32_t generation, dropped;
  uint16_t vid, pid;
  uint32_t devices_seen, receivers_seen, opens, packets, bytes;
  esp_err_t open_error;
} usb_gps_status_t;
/* Single worker owns start/poll/read/stop. USB callbacks only queue bounded data.
 * Call stop until successful before releasing the PHY or starting another host. */
esp_err_t usb_gps_start(void);
esp_err_t usb_gps_poll(void);
size_t usb_gps_read(uint8_t out[USB_GPS_BLOCK_BYTES], uint32_t *out_generation);
void usb_gps_get_status(usb_gps_status_t *out);
esp_err_t usb_gps_stop(void);
#ifdef __cplusplus
}
#endif
#endif
