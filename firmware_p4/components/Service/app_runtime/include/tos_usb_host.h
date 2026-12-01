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

#ifndef TOS_USB_HOST_H
#define TOS_USB_HOST_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define TOS_USB_MAX_BYTES       16384U
#define TOS_USB_MAX_JOBS        8U
#define TOS_USB_MAX_DEVICES     4U
#define TOS_USB_MAX_ISO_PACKETS 8U
#define TOS_USB_ZERO_PACKET     1U
#define TOS_USB_TIMEOUT_MAX_MS  30000U
typedef enum {
  TOS_USB_STARTING,
  TOS_USB_UNPLUG,
  TOS_USB_WAITING,
  TOS_USB_READY,
  TOS_USB_STOPPING,
  TOS_USB_ERROR,
  TOS_USB_STATE_COUNT
} tos_usb_state_t;
typedef enum {
  TOS_USB_OPEN,
  TOS_USB_CLOSE,
  TOS_USB_DEVICE_DESCRIPTOR,
  TOS_USB_CONFIG_DESCRIPTOR,
  TOS_USB_CLAIM,
  TOS_USB_RELEASE,
  TOS_USB_TRANSFER,
  TOS_USB_CLEAR_ENDPOINT,
  TOS_USB_OPERATION_COUNT
} tos_usb_operation_t;
typedef enum {
  TOS_USB_CONTROL,
  TOS_USB_ISOCHRONOUS,
  TOS_USB_BULK,
  TOS_USB_INTERRUPT,
  TOS_USB_TRANSFER_TYPE_COUNT
} tos_usb_transfer_type_t;
typedef enum {
  TOS_USB_COMPLETED,
  TOS_USB_FAILED,
  TOS_USB_TIMED_OUT,
  TOS_USB_CANCELED,
  TOS_USB_STALL,
  TOS_USB_OVERFLOW,
  TOS_USB_SKIPPED,
  TOS_USB_NO_DEVICE,
  TOS_USB_STATUS_COUNT
} tos_usb_transfer_status_t;
typedef struct {
  uint16_t current_ma; /* 500 by default; supported board boost limits only. */
  uint16_t filter_vid, filter_pid;
  uint8_t configuration; /* 0 = default; selected only for matching VID/PID. */
  uint8_t reserved;
} tos_usb_config_t;
typedef struct {
  uint32_t state;
  int32_t error;
  uint32_t device_count;
  uint8_t addresses[TOS_USB_MAX_DEVICES];
  uint32_t max_transfer_bytes, max_jobs, max_iso_packets;
} tos_usb_snapshot_t;
typedef struct {
  uint32_t operation, device, length, timeout_ms, flags;
  uint8_t address, interface_number, alternate_setting, endpoint;
  uint8_t transfer_type, iso_packets;
  uint16_t reserved;
  uint8_t setup[8]; /* USB little-endian setup packet; length excludes setup. */
  uint16_t iso_lengths[TOS_USB_MAX_ISO_PACKETS];
} tos_usb_request_t;
typedef struct {
  int32_t error;
  uint32_t device, actual_length, status, iso_packets;
  uint16_t iso_actual[TOS_USB_MAX_ISO_PACKETS];
  uint8_t iso_status[TOS_USB_MAX_ISO_PACKETS];
} tos_usb_result_t;
/* All operations are asynchronous. Collect consumes a completed ticket only
 * when its output buffer fits. No USB callback executes application code. */
typedef struct {
  int32_t (*start)(const tos_usb_config_t *config, uint32_t *out_session);
  int32_t (*snapshot)(uint32_t session, tos_usb_snapshot_t *out_snapshot);
  int32_t (*submit)(uint32_t session,
                    const tos_usb_request_t *request,
                    const void *out_data,
                    uint32_t data_length,
                    uint32_t *out_ticket);
  int32_t (*collect)(uint32_t session,
                     uint32_t ticket,
                     tos_usb_result_t *out_result,
                     void *in_data,
                     uint32_t capacity);
  int32_t (*cancel)(uint32_t session, uint32_t ticket);
  int32_t (*stop)(uint32_t session);
  /* ABI 1.27: retained failure stage; bounded, NUL-terminated output. */
  int32_t (*diagnostics)(uint32_t session, char *out_stage, uint32_t capacity);
} tos_usb_host_api_t;
#ifdef __cplusplus
}
#endif
#endif
