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

#ifndef RTL_SDR_USB_H
#define RTL_SDR_USB_H
#include <stddef.h>
#include "rtl_sdr_frontend.h"
#ifdef __cplusplus
extern "C" {
#endif
#define RTL_SDR_USB_BLOCK 16384U
esp_err_t rtl_sdr_usb_start(void);
esp_err_t rtl_sdr_usb_poll(void);
bool rtl_sdr_usb_connected(void);
esp_err_t rtl_sdr_usb_stream(bool enabled);
esp_err_t rtl_sdr_usb_receive(const uint8_t **out_data, size_t *out_length);
esp_err_t rtl_sdr_usb_consume(void);
esp_err_t rtl_sdr_usb_stop(void);
int rtl_sdr_usb_control(void *context, const rtl_sdr_control_t *request);
#ifdef __cplusplus
}
#endif
#endif
