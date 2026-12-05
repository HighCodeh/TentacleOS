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

#ifndef USB_UHF_H
#define USB_UHF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USB_UHF_VID            0x03EBU
#define USB_UHF_PID            0x2421U
#define USB_UHF_REPORT_BYTES   64U
#define USB_UHF_KEYBOARD_BYTES 8U

typedef enum {
  USB_UHF_REPORT_KEYBOARD = 0,
  USB_UHF_REPORT_VENDOR,
  USB_UHF_REPORT_COUNT
} usb_uhf_report_kind_t;

typedef struct {
  uint32_t generation;
  uint8_t kind, length;
  uint8_t bytes[USB_UHF_REPORT_BYTES];
} usb_uhf_report_t;

typedef enum {
  USB_UHF_OPEN_WAIT = 0,
  USB_UHF_OPEN_DEVICE,
  USB_UHF_OPEN_DEVICE_DESCRIPTOR,
  USB_UHF_OPEN_CONFIG_DESCRIPTOR,
  USB_UHF_OPEN_CONFIG_CHECK,
  USB_UHF_OPEN_REPORT_DESCRIPTOR,
  USB_UHF_OPEN_INTERFACE,
  USB_UHF_OPEN_INPUT,
  USB_UHF_OPEN_READY,
  USB_UHF_OPEN_COUNT
} usb_uhf_open_stage_t;

typedef struct {
  bool is_connected;
  uint16_t vid, pid;
  uint32_t generation, reports, bytes, dropped, devices_seen;
  esp_err_t open_error;
  // Retained until the next start/open attempt; cleanup does not erase evidence.
  uint32_t descriptors_seen, descriptors_rejected, new_devices, open_stage_ms;
  uint16_t enumerated_vid, enumerated_pid;
  uint8_t ep0_packet_bytes, open_interface;
  usb_uhf_open_stage_t open_stage;
} usb_uhf_status_t;

/* The service worker exclusively owns lifecycle, reports and USB client callbacks. */
esp_err_t usb_uhf_start(void);
esp_err_t usb_uhf_poll(void);
bool usb_uhf_read(usb_uhf_report_t *out_report);
void usb_uhf_get_status(usb_uhf_status_t *out_status);
const char *usb_uhf_open_stage_name(usb_uhf_open_stage_t stage);
esp_err_t usb_uhf_stop(void);
/* Native service only: one documented, zero-padded vendor output report. */
esp_err_t usb_uhf_command(const uint8_t *bytes, size_t length);

#ifdef __cplusplus
}
#endif
#endif
