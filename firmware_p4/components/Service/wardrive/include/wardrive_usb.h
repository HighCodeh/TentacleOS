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

#ifndef WARDRIVE_USB_H
#define WARDRIVE_USB_H
#include "usb_gps.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  WARD_USB_OFF,
  WARD_USB_UNPLUG,
  WARD_USB_SOURCE,
  WARD_USB_ROUTE,
  WARD_USB_WAIT,
  WARD_USB_NMEA,
  WARD_USB_ERROR
} wardrive_usb_state_t;
typedef struct {
  wardrive_usb_state_t state;
  esp_err_t error;
  uint32_t generation, dropped;
  bool attached, powered, native_route;
  char detail[64];
} wardrive_usb_status_t;
/* Called only by the wardrive worker; no UI/USB callback may use these. */
esp_err_t wardrive_usb_start(void);
void wardrive_usb_poll(wardrive_usb_status_t *out);
size_t wardrive_usb_read(uint8_t out[USB_GPS_BLOCK_BYTES], uint32_t *generation);
esp_err_t wardrive_usb_stop(void);
#ifdef __cplusplus
}
#endif
#endif
