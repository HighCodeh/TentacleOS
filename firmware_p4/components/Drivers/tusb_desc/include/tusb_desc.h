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

#ifndef TUSB_DESC_H
#define TUSB_DESC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "board_control.h"
#include "tinyusb.h"

// Composite device interfaces: HID (BadUSB) + CDC-ACM (companion host link).
// CDC uses two interfaces (comm + data), so the data interface is CDC+1.
#define TUSB_DESC_ITF_NUM_HID 0
#define TUSB_DESC_ITF_NUM_CDC 1 // comm; data interface = 2
#if CFG_TUD_MSC
#define TUSB_DESC_ITF_NUM_MSC   3 // mass storage (SD as USB drive), after CDC data (2)
#define TUSB_DESC_ITF_NUM_TOTAL 4
#else
#define TUSB_DESC_ITF_NUM_TOTAL 3
#endif

// Endpoint addresses
#define TUSB_DESC_EP_HID_IN    0x81
#define TUSB_DESC_EP_CDC_NOTIF 0x82
#define TUSB_DESC_EP_CDC_OUT   0x03
#define TUSB_DESC_EP_CDC_IN    0x83
#if CFG_TUD_MSC
#define TUSB_DESC_EP_MSC_OUT 0x04
#define TUSB_DESC_EP_MSC_IN  0x84
#endif

/**
 * @brief Initialize the TinyUSB driver with HID composite descriptors.
 *
 * Installs the GPIO ISR service (required for ESP32-P4 High Speed USB),
 * configures device/configuration/HID report descriptors, and installs
 * the TinyUSB driver.
 *
 * Must be called before any HID report transmission.
 *
 * @return
 *   - ESP_OK on success
 *   - ESP_FAIL if the TinyUSB driver installation fails
 */
esp_err_t busb_init(void);
// Worker-only role transition; active HID/MSC/audio sessions must finish first.
bool busb_host_claim(void);
// Nonblocking I/O lease: never use from TinyUSB callbacks or an ISR.
bool busb_device_acquire(void);
// Drain device callbacks if installed; safe across an ongoing role transition.
esp_err_t busb_device_quiesce(void);
// Called only by the TinyUSB SET_CONFIGURATION completion callback.
void busb_device_mounted(void);
void busb_device_release(void);
typedef esp_err_t (*busb_device_cleanup_cb_t)(void);
// Register with a device lease held; callback runs after USB task teardown.
void busb_set_device_cleanup_cb(busb_device_cleanup_cb_t callback);
void busb_host_release(void);
bool busb_host_owned(void);
esp_err_t usb_mux_set_host(bool enabled);

#define BUSB_AUTH_PACKET_SIZE 64U
esp_err_t busb_auth_open(void);
esp_err_t busb_auth_close(void);
esp_err_t busb_auth_receive(uint8_t out_packet[BUSB_AUTH_PACKET_SIZE]);
esp_err_t busb_auth_send(const uint8_t packet[BUSB_AUTH_PACKET_SIZE]);
esp_err_t busb_auth_connection(bool *out_connected);

// Explicit HID sessions only; ordinary native USB exposes CDC without a keyboard.
esp_err_t busb_set_hid_exposed(bool exposed);

/**
 * @brief Advertise (or hide) the mass-storage interface on the composite.
 *
 * MSC must only be exposed while the SD is actually handed to the USB host,
 * because the storage-backed SCSI callbacks assume an initialized handle. Off by
 * default; enter/exit mass-storage mode via this before/after switching the mux.
 * If TinyUSB is already up, the host is re-enumerated so it re-reads the config.
 *
 * @param exposed  true while mass-storage mode is active; false otherwise.
 */
void busb_set_msc_exposed(bool exposed);

// Worker-only optional audio layout. MSC always takes priority. No mux change.
esp_err_t busb_set_voice_exposed(bool exposed);
bool busb_voice_is_exposed(void);
bool busb_msc_is_exposed(void);
bool busb_hid_is_exposed(void);

/**
 * @brief Configure the USB-C data mux (TS3USB221) and default it to the UART
 *        bridge.
 *
 * The single Type-C connector is muxed between the CP2105 USB-UART bridge and
 * the P4 native USB PHY. Call once at boot so the pin is owned and deterministic
 * (serial console / flashing available by default).
 */
void usb_mux_init(void);
void usb_mux_bind_controls(const board_control_ops_t *ops);
// UI-safe enqueue. Poll result; ESP_OK here means accepted, not connected.
esp_err_t usb_mux_request_native(bool native);
esp_err_t usb_mux_result(void);

/**
 * @brief Switch the USB-C data lines; blocking worker-only API. UI uses request_native.
 *
 * @param native  true = P4 native USB (TinyUSB HID + CDC); false = CP2105
 *                USB-UART bridge. Selecting native brings the TinyUSB composite
 *                up first. Only one path is live at a time (shared connector).
 * @return ESP_OK after confirmed switching, or a control/transport/TinyUSB error.
 */
esp_err_t usb_mux_set_native(bool native);

/** @brief Whether the mux currently routes to the P4 native USB. */
bool usb_mux_is_native(void);

#ifdef __cplusplus
}
#endif

#endif // TUSB_DESC_H
