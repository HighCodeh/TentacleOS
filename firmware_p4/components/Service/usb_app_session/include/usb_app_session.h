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

#ifndef USB_APP_SESSION_H
#define USB_APP_SESSION_H
#include "esp_err.h"
#include "tos_usb_host.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t usb_app_session_start(void *owner, const tos_usb_config_t *config, uint32_t *out_session);
esp_err_t usb_app_session_snapshot(void *owner, uint32_t session, tos_usb_snapshot_t *out_snapshot);
esp_err_t usb_app_session_submit(void *owner,
                                 uint32_t session,
                                 const tos_usb_request_t *request,
                                 const void *data,
                                 uint32_t size,
                                 uint32_t *out_ticket);
esp_err_t usb_app_session_collect(void *owner,
                                  uint32_t session,
                                  uint32_t ticket,
                                  tos_usb_result_t *out_result,
                                  void *data,
                                  uint32_t capacity);
esp_err_t usb_app_session_cancel(void *owner, uint32_t session, uint32_t ticket);
esp_err_t usb_app_session_stop(void *owner, uint32_t session);
esp_err_t
usb_app_session_diagnostics(void *owner, uint32_t session, char *out_stage, uint32_t capacity);
void usb_app_session_cancel_owner(void *owner);
#ifdef __cplusplus
}
#endif
#endif
