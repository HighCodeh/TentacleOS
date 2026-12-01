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

#ifndef USB_APP_HOST_H
#define USB_APP_HOST_H
#include <stdbool.h>
#include "esp_err.h"
#include "tos_usb_host.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct usb_app_host usb_app_host_t;
esp_err_t usb_app_host_create(const tos_usb_config_t *config, usb_app_host_t **out_host);
void usb_app_host_step(usb_app_host_t *host);
esp_err_t usb_app_host_submit(usb_app_host_t *host,
                              const tos_usb_request_t *request,
                              const void *data,
                              uint32_t size,
                              uint32_t *out_ticket);
esp_err_t usb_app_host_collect(usb_app_host_t *host,
                               uint32_t ticket,
                               tos_usb_result_t *out_result,
                               void *data,
                               uint32_t capacity);
esp_err_t usb_app_host_cancel(usb_app_host_t *host, uint32_t ticket);
void usb_app_host_snapshot(usb_app_host_t *host, tos_usb_snapshot_t *out_snapshot);
esp_err_t usb_app_host_destroy(usb_app_host_t *host);
#ifdef __cplusplus
}
#endif
#endif
