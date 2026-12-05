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

#include "usb_uhf.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "usb/usb_host.h"

#include "sys_prio.h"

#define UHF_QUEUE_DEPTH             64U
#define UHF_TRANSFERS_PER_INTERFACE 4U
#define UHF_TRANSFERS               (USB_UHF_REPORT_COUNT * UHF_TRANSFERS_PER_INTERFACE)
#define UHF_USB_STACK_BYTES         6144U
#define UHF_USB_WAIT_MS             10U
#define UHF_CLIENT_EVENTS           16U
#define UHF_CONTROL_TIMEOUT_US      1000000LL
#define UHF_CONTROL_SETUP_BYTES     8U
#define UHF_CONTROL_BYTES           256U
#define UHF_DESC_MIN_BYTES          2U
#define UHF_INTERFACE_BYTES         9U
#define UHF_ENDPOINT_BYTES          7U
#define UHF_A7_CONFIG_CHAIN_BYTES   66U
#define UHF_HID_DESCRIPTOR          0x21U
#define UHF_REPORT_DESCRIPTOR       0x22U
#define UHF_HID_CLASS               3U
#define UHF_BOOT_SUBCLASS           1U
#define UHF_KEYBOARD_PROTOCOL       1U
#define UHF_INTERRUPT_TYPE          3U
#define UHF_ENDPOINT_TYPE_MASK      3U
#define UHF_ENDPOINT_INPUT          0x80U
#define UHF_DESCRIPTOR_INPUT        0x81U
#define UHF_GET_DESCRIPTOR          0x06U
#define UHF_BYTE_SHIFT              8U
#define UHF_NO_INTERFACE            UINT8_MAX

static const char *TAG = "USB_UHF";

static const uint8_t A7_PADDED_CONFIG[] = {
    0x09, 0x02, 0x52, 0x00, 0x02, 0x01, 0x00, 0xC0, 0x32, 0x09, 0x04, 0x00, 0x00, 0x02,
    0x03, 0x00, 0x00, 0x00, 0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x22, 0x00, 0x07,
    0x05, 0x82, 0x03, 0x40, 0x00, 0x01, 0x07, 0x05, 0x01, 0x03, 0x40, 0x00, 0x01, 0x09,
    0x04, 0x01, 0x00, 0x01, 0x03, 0x00, 0x01, 0x00, 0x09, 0x21, 0x11, 0x01, 0x00, 0x01,
    0x22, 0x3F, 0x00, 0x07, 0x05, 0x81, 0x03, 0x08, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

static const uint8_t KEYBOARD_DESCRIPTOR[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x03, 0x95, 0x05, 0x75, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x03, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0xFF, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0};
static const uint8_t VENDOR_DESCRIPTOR[] = {0x06, 0x00, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x09, 0x02,
                                            0x15, 0x00, 0x26, 0x00, 0xFF, 0x75, 0x08, 0x95, 0x40,
                                            0x81, 0x06, 0x09, 0x02, 0x15, 0x00, 0x26, 0x00, 0xFF,
                                            0x75, 0x08, 0x95, 0x40, 0x91, 0x06, 0xC0};

typedef struct {
  uint8_t number, endpoint, output_endpoint;
  uint16_t packet_bytes, descriptor_bytes;
  bool is_present, is_claimed;
} usb_uhf_interface_t;

typedef struct {
  usb_transfer_t *transfer;
  uint8_t kind;
  bool is_pending, is_ready;
} usb_uhf_transfer_t;

static usb_host_client_handle_t s_client;
static usb_device_handle_t s_device;
static usb_transfer_t *s_control, *s_output;
static usb_uhf_transfer_t s_transfers[UHF_TRANSFERS];
static usb_uhf_interface_t s_interfaces[USB_UHF_REPORT_COUNT];
static usb_uhf_report_t *s_queue;
static uint32_t s_queue_head, s_queue_count;
static uint8_t s_address;
static bool s_has_host, s_is_gone, s_control_pending, s_output_pending, s_is_streaming;
static atomic_bool s_daemon_stop, s_daemon_done, s_is_connected;
static atomic_uint s_generation, s_reports, s_bytes, s_dropped, s_devices_seen, s_vid, s_pid;
static atomic_int s_open_error, s_stream_error;
static atomic_int s_shutdown_result;
static atomic_uint s_ep0_packet_bytes, s_open_interface, s_open_stage, s_open_stage_ms;
static atomic_uint s_descriptors_seen, s_descriptors_rejected, s_new_devices;
static atomic_uint s_enumerated_vid, s_enumerated_pid;
static portMUX_TYPE s_diagnostic_lock = portMUX_INITIALIZER_UNLOCKED;

static void host_worker(void *arg);
static void client_event(const usb_host_client_event_msg_t *event, void *arg);
static void completed(usb_transfer_t *transfer);
static bool allow_enumeration(const usb_device_desc_t *descriptor, uint8_t *configuration);
static esp_err_t qualify_config(const usb_config_desc_t *config);
static esp_err_t qualify_report(uint8_t kind);
static esp_err_t submit(usb_uhf_transfer_t *slot);
static esp_err_t close_device(void);
static void reset_queue(void);
static void handle_events(uint32_t wait_ms);
static esp_err_t shutdown_host(void);
static void open_stage(usb_uhf_open_stage_t stage, uint8_t interface);
static bool valid_ep0_packet_size(uint8_t bytes);
static void set_ep0_packet_size(uint8_t bytes);

esp_err_t usb_uhf_start(void) {
  if (s_has_host || s_queue != NULL)
    return ESP_ERR_INVALID_STATE;
  s_queue =
      heap_caps_calloc(UHF_QUEUE_DEPTH, sizeof(*s_queue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_queue == NULL) {
    ESP_LOGE(TAG, "Cannot allocate HID report queue");
    return ESP_ERR_NO_MEM;
  }
  memset(s_interfaces, 0, sizeof(s_interfaces));
  memset(s_transfers, 0, sizeof(s_transfers));
  s_address = 0;
  s_is_gone = s_control_pending = s_output_pending = s_is_streaming = false;
  s_queue_head = s_queue_count = 0;
  atomic_store(&s_daemon_stop, false);
  atomic_store(&s_daemon_done, true);
  atomic_store(&s_is_connected, false);
  atomic_store(&s_generation, 1);
  atomic_store(&s_reports, 0);
  atomic_store(&s_bytes, 0);
  atomic_store(&s_dropped, 0);
  atomic_store(&s_devices_seen, 0);
  atomic_store(&s_vid, 0);
  atomic_store(&s_pid, 0);
  atomic_store(&s_open_error, ESP_OK);
  atomic_store(&s_stream_error, ESP_OK);
  portENTER_CRITICAL(&s_diagnostic_lock);
  atomic_store(&s_ep0_packet_bytes, 0);
  atomic_store(&s_descriptors_seen, 0);
  atomic_store(&s_descriptors_rejected, 0);
  atomic_store(&s_new_devices, 0);
  atomic_store(&s_enumerated_vid, 0);
  atomic_store(&s_enumerated_pid, 0);
  portEXIT_CRITICAL(&s_diagnostic_lock);
  open_stage(USB_UHF_OPEN_WAIT, UHF_NO_INTERFACE);
  atomic_store(&s_shutdown_result, ESP_ERR_NOT_FINISHED);
  usb_host_config_t config = {.intr_flags = ESP_INTR_FLAG_LEVEL1,
                              .enum_filter_cb = allow_enumeration};
  esp_err_t err = usb_host_install(&config);
  if (err != ESP_OK)
    return err;
  s_has_host = true;
  atomic_store(&s_daemon_done, false);
  if (xTaskCreatePinnedToCoreWithCaps(host_worker,
                                      "uhf_usb",
                                      UHF_USB_STACK_BYTES,
                                      NULL,
                                      SYS_PRIO_SERVICE_HI,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    atomic_store(&s_daemon_done, true);
    ESP_LOGE(TAG, "Cannot create USB event worker");
    return ESP_ERR_NO_MEM;
  }
  usb_host_client_config_t client = {
      .is_synchronous = false,
      .max_num_event_msg = UHF_CLIENT_EVENTS,
      .async = {.client_event_callback = client_event, .callback_arg = NULL}};
  err = usb_host_client_register(&client, &s_client);
  if (err != ESP_OK)
    return err;
  err = usb_host_transfer_alloc(UHF_CONTROL_BYTES, 0, &s_control);
  if (err != ESP_OK)
    return err;
  err = usb_host_transfer_alloc(USB_UHF_REPORT_BYTES, 0, &s_output);
  if (err != ESP_OK)
    return err;
  for (uint32_t i = 0; i < UHF_TRANSFERS; i++) {
    s_transfers[i].kind = i / UHF_TRANSFERS_PER_INTERFACE;
    err = usb_host_transfer_alloc(USB_UHF_REPORT_BYTES, 0, &s_transfers[i].transfer);
    if (err != ESP_OK)
      return err;
  }
  return ESP_OK;
}

esp_err_t usb_uhf_poll(void) {
  if (s_client == NULL)
    return ESP_ERR_INVALID_STATE;
  handle_events(0);
  if (s_is_gone) {
    esp_err_t err = close_device();
    if (err != ESP_OK)
      return err == ESP_ERR_NOT_FINISHED ? ESP_OK : err;
  }
  if (s_device == NULL && s_address != 0) {
    uint8_t address = s_address;
    s_address = 0;
    atomic_store(&s_open_error, ESP_OK);
    set_ep0_packet_size(0);
    open_stage(USB_UHF_OPEN_DEVICE, UHF_NO_INTERFACE);
    esp_err_t err = usb_host_device_open(s_client, address, &s_device);
    if (err != ESP_OK) {
      atomic_store(&s_open_error, err);
      return err == ESP_ERR_NOT_FOUND ? ESP_OK : err;
    }
    const usb_device_desc_t *descriptor;
    const usb_config_desc_t *config;
    open_stage(USB_UHF_OPEN_DEVICE_DESCRIPTOR, UHF_NO_INTERFACE);
    err = usb_host_get_device_descriptor(s_device, &descriptor);
    if (err == ESP_OK) {
      atomic_fetch_add(&s_devices_seen, 1);
      atomic_store(&s_vid, descriptor->idVendor);
      atomic_store(&s_pid, descriptor->idProduct);
      if (descriptor->idVendor != USB_UHF_VID || descriptor->idProduct != USB_UHF_PID)
        err = ESP_ERR_NOT_SUPPORTED;
      else if (!valid_ep0_packet_size(descriptor->bMaxPacketSize0))
        err = ESP_ERR_INVALID_RESPONSE;
      else
        set_ep0_packet_size(descriptor->bMaxPacketSize0);
    }
    if (err == ESP_OK) {
      open_stage(USB_UHF_OPEN_CONFIG_DESCRIPTOR, UHF_NO_INTERFACE);
      err = usb_host_get_active_config_descriptor(s_device, &config);
    }
    if (err == ESP_OK) {
      open_stage(USB_UHF_OPEN_CONFIG_CHECK, UHF_NO_INTERFACE);
      err = qualify_config(config);
    }
    for (uint8_t kind = 0; err == ESP_OK && kind < USB_UHF_REPORT_COUNT; kind++) {
      if (!s_interfaces[kind].is_present)
        continue;
      open_stage(USB_UHF_OPEN_REPORT_DESCRIPTOR, s_interfaces[kind].number);
      err = qualify_report(kind);
      if (kind == USB_UHF_REPORT_KEYBOARD && err == ESP_ERR_NOT_SUPPORTED) {
        s_interfaces[kind].is_present = false;
        err = ESP_OK;
      }
    }
    for (uint8_t kind = 0; err == ESP_OK && kind < USB_UHF_REPORT_COUNT; kind++) {
      if (!s_interfaces[kind].is_present)
        continue;
      open_stage(USB_UHF_OPEN_INTERFACE, s_interfaces[kind].number);
      err = usb_host_interface_claim(s_client, s_device, s_interfaces[kind].number, 0);
      s_interfaces[kind].is_claimed = err == ESP_OK;
    }
    if (err == ESP_OK) {
      reset_queue();
      s_is_streaming = true;
      for (uint32_t i = 0; err == ESP_OK && i < UHF_TRANSFERS; i++)
        if (s_interfaces[s_transfers[i].kind].is_claimed) {
          open_stage(USB_UHF_OPEN_INPUT, s_interfaces[s_transfers[i].kind].number);
          err = submit(&s_transfers[i]);
        }
    }
    atomic_store(&s_open_error, err);
    if (err != ESP_OK)
      return err;
    atomic_store(&s_is_connected, true);
    open_stage(USB_UHF_OPEN_READY, UHF_NO_INTERFACE);
    ESP_LOGI(TAG, "Qualified A7 composite HID input interfaces");
  }
  return atomic_exchange(&s_stream_error, ESP_OK);
}

bool usb_uhf_read(usb_uhf_report_t *out_report) {
  if (out_report == NULL || s_queue_count == 0)
    return false;
  *out_report = s_queue[s_queue_head];
  s_queue_head = (s_queue_head + 1U) % UHF_QUEUE_DEPTH;
  s_queue_count--;
  return true;
}

void usb_uhf_get_status(usb_uhf_status_t *out_status) {
  if (out_status == NULL)
    return;
  portENTER_CRITICAL(&s_diagnostic_lock);
  *out_status = (usb_uhf_status_t){.is_connected = atomic_load(&s_is_connected),
                                   .vid = atomic_load(&s_vid),
                                   .pid = atomic_load(&s_pid),
                                   .generation = atomic_load(&s_generation),
                                   .reports = atomic_load(&s_reports),
                                   .bytes = atomic_load(&s_bytes),
                                   .dropped = atomic_load(&s_dropped),
                                   .devices_seen = atomic_load(&s_devices_seen),
                                   .open_error = atomic_load(&s_open_error),
                                   .descriptors_seen = atomic_load(&s_descriptors_seen),
                                   .descriptors_rejected = atomic_load(&s_descriptors_rejected),
                                   .new_devices = atomic_load(&s_new_devices),
                                   .enumerated_vid = atomic_load(&s_enumerated_vid),
                                   .enumerated_pid = atomic_load(&s_enumerated_pid),
                                   .ep0_packet_bytes = atomic_load(&s_ep0_packet_bytes),
                                   .open_interface = atomic_load(&s_open_interface),
                                   .open_stage = atomic_load(&s_open_stage),
                                   .open_stage_ms = atomic_load(&s_open_stage_ms)};
  portEXIT_CRITICAL(&s_diagnostic_lock);
}

const char *usb_uhf_open_stage_name(usb_uhf_open_stage_t stage) {
  static const char *const names[USB_UHF_OPEN_COUNT] = {"waiting",
                                                        "device-open",
                                                        "device-descriptor",
                                                        "config-descriptor",
                                                        "config-check",
                                                        "report-descriptor",
                                                        "interface-claim",
                                                        "input-submit",
                                                        "ready"};
  return stage < USB_UHF_OPEN_COUNT && (int)stage >= 0 ? names[stage] : "unknown";
}

static void open_stage(usb_uhf_open_stage_t stage, uint8_t interface) {
  uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
  portENTER_CRITICAL(&s_diagnostic_lock);
  atomic_store(&s_open_interface, interface);
  atomic_store(&s_open_stage_ms, now_ms);
  atomic_store(&s_open_stage, stage);
  portEXIT_CRITICAL(&s_diagnostic_lock);
}

static bool valid_ep0_packet_size(uint8_t bytes) {
  return bytes == 8U || bytes == 16U || bytes == 32U || bytes == 64U;
}

static void set_ep0_packet_size(uint8_t bytes) {
  portENTER_CRITICAL(&s_diagnostic_lock);
  atomic_store(&s_ep0_packet_bytes, bytes);
  portEXIT_CRITICAL(&s_diagnostic_lock);
}

esp_err_t usb_uhf_command(const uint8_t *bytes, size_t length) {
  if (bytes == NULL || length == 0 || length > USB_UHF_REPORT_BYTES)
    return ESP_ERR_INVALID_ARG;
  if (!atomic_load(&s_is_connected) || s_is_gone || s_control_pending || s_output_pending)
    return ESP_ERR_INVALID_STATE;
  usb_uhf_interface_t *interface = &s_interfaces[USB_UHF_REPORT_VENDOR];
  if (interface->output_endpoint == 0)
    return ESP_ERR_NOT_SUPPORTED;
  usb_transfer_t *transfer = s_output;
  memset(transfer->data_buffer, 0, USB_UHF_REPORT_BYTES);
  memcpy(transfer->data_buffer, bytes, length);
  transfer->device_handle = s_device;
  transfer->num_bytes = USB_UHF_REPORT_BYTES;
  transfer->callback = completed;
  transfer->bEndpointAddress = interface->output_endpoint;
  s_output_pending = true;
  esp_err_t err = usb_host_transfer_submit(transfer);
  if (err != ESP_OK)
    s_output_pending = false;
  if (err != ESP_OK)
    return err;
  int64_t deadline = esp_timer_get_time() + UHF_CONTROL_TIMEOUT_US;
  while ((s_output_pending || s_control_pending) && esp_timer_get_time() < deadline)
    handle_events(UHF_USB_WAIT_MS);
  if (s_output_pending || s_control_pending)
    return ESP_ERR_TIMEOUT;
  if (s_is_gone || transfer->status != USB_TRANSFER_STATUS_COMPLETED)
    return ESP_FAIL;
  return transfer->actual_num_bytes == USB_UHF_REPORT_BYTES ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t usb_uhf_stop(void) {
  atomic_store(&s_is_connected, false);
  esp_err_t err;
  if (s_has_host && atomic_load(&s_daemon_stop)) {
    // The daemon owns every host-library operation after the shutdown handoff.
    if (!atomic_load(&s_daemon_done)) {
      err = atomic_load(&s_shutdown_result);
      return err == ESP_OK ? ESP_ERR_NOT_FINISHED : err;
    }
    err = atomic_load(&s_shutdown_result);
    if (err != ESP_OK)
      return err;
    s_has_host = false;
  } else {
    if (s_has_host) {
      // Stop new enumeration and cancel pending EP0 before client teardown.
      err = usb_host_lib_set_root_port_power(false);
      if (err != ESP_OK)
        return err;
    }
    err = close_device();
    if (err != ESP_OK)
      return err;
    if (s_client != NULL) {
      err = usb_host_client_deregister(s_client);
      if (err != ESP_OK)
        return err;
      s_client = NULL;
    }
    if (s_has_host) {
      if (!atomic_load(&s_daemon_done)) {
        atomic_store(&s_daemon_stop, true);
        return ESP_ERR_NOT_FINISHED;
      }
      // Task creation failed: no daemon exists, so this caller owns the drain.
      err = shutdown_host();
      if (err != ESP_OK)
        return err;
      s_has_host = false;
    }
  }
  usb_host_transfer_free(s_control);
  s_control = NULL;
  usb_host_transfer_free(s_output);
  s_output = NULL;
  for (uint32_t i = 0; i < UHF_TRANSFERS; i++) {
    usb_host_transfer_free(s_transfers[i].transfer);
    s_transfers[i].transfer = NULL;
  }
  free(s_queue);
  s_queue = NULL;
  s_queue_head = s_queue_count = 0;
  return ESP_OK;
}

static void host_worker(void *arg) {
  (void)arg;
  for (;;) {
    if (atomic_load(&s_daemon_stop)) {
      esp_err_t err = shutdown_host();
      atomic_store(&s_shutdown_result, err);
      if (err == ESP_OK)
        break;
      vTaskDelay(pdMS_TO_TICKS(UHF_USB_WAIT_MS));
      continue;
    }
    uint32_t flags = 0;
    usb_host_lib_handle_events(pdMS_TO_TICKS(UHF_USB_WAIT_MS), &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
  atomic_store(&s_daemon_done, true);
  vTaskDeleteWithCaps(NULL);
}

static esp_err_t shutdown_host(void) {
  // Counts alone omit NO_CLIENTS/ALL_FREE and pending processing flags. The
  // sole event owner drains both before uninstall and remains alive on errors.
  esp_err_t err = usb_host_lib_handle_events(0, NULL);
  if (err != ESP_OK)
    return err;
  err = usb_host_device_free_all();
  if (err != ESP_OK && err != ESP_ERR_NOT_FINISHED)
    return err;
  usb_host_lib_info_t info;
  err = usb_host_lib_info(&info);
  if (err != ESP_OK)
    return err;
  if (info.num_clients != 0 || info.num_devices != 0)
    return ESP_ERR_NOT_FINISHED;
  err = usb_host_lib_handle_events(0, NULL);
  return err == ESP_OK ? usb_host_uninstall() : err;
}

static void client_event(const usb_host_client_event_msg_t *event, void *arg) {
  (void)arg;
  if (event->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    portENTER_CRITICAL(&s_diagnostic_lock);
    atomic_fetch_add(&s_new_devices, 1);
    portEXIT_CRITICAL(&s_diagnostic_lock);
    s_address = event->new_dev.address;
  }
  if (event->event == USB_HOST_CLIENT_EVENT_DEV_GONE && event->dev_gone.dev_hdl == s_device) {
    s_is_gone = true;
    s_is_streaming = false;
    // Endpoint completions can precede DEV_GONE in the same client event pass.
    atomic_store(&s_stream_error, ESP_OK);
    atomic_store(&s_is_connected, false);
    reset_queue();
  }
}

static void completed(usb_transfer_t *transfer) {
  if (transfer == s_output) {
    s_output_pending = false;
    return;
  }
  if (transfer == s_control) {
    s_control_pending = false;
    return;
  }
  usb_uhf_transfer_t *slot = transfer->context;
  slot->is_pending = false;
  if (!s_is_streaming)
    return;
  if (transfer->status != USB_TRANSFER_STATUS_COMPLETED) {
    atomic_store(&s_stream_error, ESP_FAIL);
    s_is_streaming = false;
    return;
  }
  if (transfer->actual_num_bytes != s_interfaces[slot->kind].packet_bytes) {
    atomic_store(&s_stream_error, ESP_ERR_INVALID_SIZE);
    s_is_streaming = false;
    return;
  }
  atomic_fetch_add(&s_reports, 1);
  atomic_fetch_add(&s_bytes, transfer->actual_num_bytes);
  if (s_queue_count == UHF_QUEUE_DEPTH) {
    atomic_fetch_add(&s_dropped, 1);
    reset_queue();
  }
  usb_uhf_report_t *report = &s_queue[(s_queue_head + s_queue_count) % UHF_QUEUE_DEPTH];
  report->generation = atomic_load(&s_generation);
  report->kind = slot->kind;
  report->length = transfer->actual_num_bytes;
  memcpy(report->bytes, transfer->data_buffer, report->length);
  s_queue_count++;
  esp_err_t err = submit(slot);
  if (err != ESP_OK) {
    atomic_store(&s_stream_error, err);
    s_is_streaming = false;
  }
}

static bool allow_enumeration(const usb_device_desc_t *descriptor, uint8_t *configuration) {
  (void)configuration;
  portENTER_CRITICAL(&s_diagnostic_lock);
  atomic_fetch_add(&s_descriptors_seen, 1);
  atomic_store(&s_enumerated_vid, descriptor->idVendor);
  atomic_store(&s_enumerated_pid, descriptor->idProduct);
  bool allowed = descriptor->idVendor == USB_UHF_VID && descriptor->idProduct == USB_UHF_PID;
  if (!allowed)
    atomic_fetch_add(&s_descriptors_rejected, 1);
  portEXIT_CRITICAL(&s_diagnostic_lock);
  return allowed;
}

static esp_err_t qualify_config(const usb_config_desc_t *config) {
  memset(s_interfaces, 0, sizeof(s_interfaces));
  const uint8_t *bytes = (const uint8_t *)config;
  size_t total_bytes = config->wTotalLength;
  // This captured A7 configuration includes 16 zero bytes after its descriptor chain.
  if (total_bytes == sizeof(A7_PADDED_CONFIG) && atomic_load(&s_vid) == USB_UHF_VID &&
      atomic_load(&s_pid) == USB_UHF_PID &&
      memcmp(bytes, A7_PADDED_CONFIG, sizeof(A7_PADDED_CONFIG)) == 0)
    total_bytes = UHF_A7_CONFIG_CHAIN_BYTES;
  usb_uhf_interface_t *current = NULL;
  if (config->bNumInterfaces != USB_UHF_REPORT_COUNT || config->bLength < UHF_DESC_MIN_BYTES ||
      config->bLength > total_bytes)
    return ESP_ERR_NOT_SUPPORTED;
  for (size_t offset = config->bLength; offset < total_bytes;) {
    if (total_bytes - offset < UHF_DESC_MIN_BYTES)
      return ESP_ERR_INVALID_RESPONSE;
    uint8_t length = bytes[offset];
    uint8_t type = bytes[offset + 1U];
    if (length < UHF_DESC_MIN_BYTES || length > total_bytes - offset)
      return ESP_ERR_INVALID_RESPONSE;
    const uint8_t *item = bytes + offset;
    if (type == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
      current = NULL;
      if (length < UHF_INTERFACE_BYTES || item[3] != 0 || item[5] != UHF_HID_CLASS)
        return ESP_ERR_NOT_SUPPORTED;
      uint8_t kind;
      if ((item[6] == 0 || item[6] == UHF_BOOT_SUBCLASS) && item[7] == UHF_KEYBOARD_PROTOCOL)
        kind = USB_UHF_REPORT_KEYBOARD;
      else if (item[6] == 0 && item[7] == 0)
        kind = USB_UHF_REPORT_VENDOR;
      else
        return ESP_ERR_NOT_SUPPORTED;
      current = &s_interfaces[kind];
      if (current->is_present)
        return ESP_ERR_NOT_SUPPORTED;
      current->is_present = true;
      current->number = item[2];
    } else if (current != NULL && type == UHF_HID_DESCRIPTOR) {
      if (length != UHF_INTERFACE_BYTES || item[5] != 1 || item[6] != UHF_REPORT_DESCRIPTOR)
        return ESP_ERR_NOT_SUPPORTED;
      current->descriptor_bytes = item[7] | ((uint16_t)item[8] << UHF_BYTE_SHIFT);
    } else if (current != NULL && type == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
      if (length < UHF_ENDPOINT_BYTES)
        return ESP_ERR_INVALID_RESPONSE;
      if ((item[2] & UHF_ENDPOINT_INPUT) != 0) {
        if (current->endpoint != 0 || (item[3] & UHF_ENDPOINT_TYPE_MASK) != UHF_INTERRUPT_TYPE ||
            item[6] == 0)
          return ESP_ERR_NOT_SUPPORTED;
        current->endpoint = item[2];
        current->packet_bytes = item[4] | ((uint16_t)item[5] << UHF_BYTE_SHIFT);
      } else if (current == &s_interfaces[USB_UHF_REPORT_VENDOR]) {
        uint16_t packet_bytes = item[4] | ((uint16_t)item[5] << UHF_BYTE_SHIFT);
        if (current->output_endpoint != 0 || packet_bytes != USB_UHF_REPORT_BYTES ||
            (item[3] & UHF_ENDPOINT_TYPE_MASK) != UHF_INTERRUPT_TYPE || item[6] == 0)
          return ESP_ERR_NOT_SUPPORTED;
        current->output_endpoint = item[2];
      }
    }
    offset += length;
  }
  for (uint8_t kind = 0; kind < USB_UHF_REPORT_COUNT; kind++) {
    uint16_t expected_packet =
        kind == USB_UHF_REPORT_KEYBOARD ? USB_UHF_KEYBOARD_BYTES : USB_UHF_REPORT_BYTES;
    size_t expected_descriptor =
        kind == USB_UHF_REPORT_KEYBOARD ? sizeof(KEYBOARD_DESCRIPTOR) : sizeof(VENDOR_DESCRIPTOR);
    usb_uhf_interface_t *interface = &s_interfaces[kind];
    if (!interface->is_present || interface->endpoint == 0 ||
        interface->packet_bytes != expected_packet ||
        interface->descriptor_bytes != expected_descriptor) {
      if (kind == USB_UHF_REPORT_VENDOR)
        return ESP_ERR_NOT_SUPPORTED;
      interface->is_present = false;
    }
  }
  if (s_interfaces[USB_UHF_REPORT_VENDOR].output_endpoint == 0)
    return ESP_ERR_NOT_SUPPORTED;
  if (s_interfaces[USB_UHF_REPORT_KEYBOARD].is_present &&
      (s_interfaces[0].number == s_interfaces[1].number ||
       s_interfaces[0].endpoint == s_interfaces[1].endpoint))
    return ESP_ERR_NOT_SUPPORTED;
  return ESP_OK;
}

static esp_err_t qualify_report(uint8_t kind) {
  if (kind >= USB_UHF_REPORT_COUNT || s_control == NULL)
    return ESP_ERR_INVALID_ARG;
  const uint8_t *expected =
      kind == USB_UHF_REPORT_KEYBOARD ? KEYBOARD_DESCRIPTOR : VENDOR_DESCRIPTOR;
  size_t expected_length =
      kind == USB_UHF_REPORT_KEYBOARD ? sizeof(KEYBOARD_DESCRIPTOR) : sizeof(VENDOR_DESCRIPTOR);
  size_t length = s_interfaces[kind].descriptor_bytes;
  uint8_t packet_bytes = atomic_load(&s_ep0_packet_bytes);
  if (!valid_ep0_packet_size(packet_bytes))
    return ESP_ERR_INVALID_RESPONSE;
  if (length != expected_length)
    return ESP_ERR_NOT_SUPPORTED;
  // EP0 IN receives whole packets; wLength and descriptor validation stay exact.
  size_t receive_bytes = ((length + packet_bytes - 1U) / packet_bytes) * packet_bytes;
  if (UHF_CONTROL_SETUP_BYTES + receive_bytes > s_control->data_buffer_size)
    return ESP_ERR_INVALID_SIZE;
  usb_setup_packet_t *setup = (usb_setup_packet_t *)s_control->data_buffer;
  *setup = (usb_setup_packet_t){.bmRequestType = UHF_DESCRIPTOR_INPUT,
                                .bRequest = UHF_GET_DESCRIPTOR,
                                .wValue = UHF_REPORT_DESCRIPTOR << UHF_BYTE_SHIFT,
                                .wIndex = s_interfaces[kind].number,
                                .wLength = length};
  s_control->device_handle = s_device;
  s_control->bEndpointAddress = 0;
  s_control->num_bytes = UHF_CONTROL_SETUP_BYTES + receive_bytes;
  s_control->callback = completed;
  s_control_pending = true;
  esp_err_t err = usb_host_transfer_submit_control(s_client, s_control);
  if (err != ESP_OK) {
    s_control_pending = false;
    return err;
  }
  int64_t deadline = esp_timer_get_time() + UHF_CONTROL_TIMEOUT_US;
  while (s_control_pending && esp_timer_get_time() < deadline)
    handle_events(UHF_USB_WAIT_MS);
  if (s_control_pending)
    return ESP_ERR_TIMEOUT;
  if (s_is_gone)
    return ESP_ERR_NOT_FOUND;
  if (s_control->status != USB_TRANSFER_STATUS_COMPLETED ||
      s_control->actual_num_bytes != (int)(UHF_CONTROL_SETUP_BYTES + length) ||
      memcmp(s_control->data_buffer + UHF_CONTROL_SETUP_BYTES, expected, length) != 0)
    return ESP_ERR_NOT_SUPPORTED;
  return ESP_OK;
}

static esp_err_t submit(usb_uhf_transfer_t *slot) {
  usb_transfer_t *transfer = slot->transfer;
  usb_uhf_interface_t *interface = &s_interfaces[slot->kind];
  transfer->device_handle = s_device;
  transfer->bEndpointAddress = interface->endpoint;
  transfer->num_bytes = interface->packet_bytes;
  transfer->callback = completed;
  transfer->context = slot;
  slot->is_pending = true;
  slot->is_ready = false;
  esp_err_t err = usb_host_transfer_submit(transfer);
  if (err != ESP_OK)
    slot->is_pending = false;
  return err;
}

static esp_err_t close_device(void) {
  s_is_streaming = false;
  atomic_store(&s_is_connected, false);
  if (s_control_pending) {
    // EP0 cannot be flushed; root-port shutdown cancels its pending transfer.
    usb_host_lib_set_root_port_power(false);
    handle_events(UHF_USB_WAIT_MS);
    if (s_control_pending)
      return ESP_ERR_NOT_FINISHED;
  }
  if (s_output_pending) {
    (void)usb_host_endpoint_halt(s_device, s_interfaces[USB_UHF_REPORT_VENDOR].output_endpoint);
    (void)usb_host_endpoint_flush(s_device, s_interfaces[USB_UHF_REPORT_VENDOR].output_endpoint);
    handle_events(UHF_USB_WAIT_MS);
    if (s_output_pending)
      return ESP_ERR_NOT_FINISHED;
  }
  bool has_pending = false;
  for (uint8_t kind = 0; kind < USB_UHF_REPORT_COUNT; kind++) {
    if (!s_interfaces[kind].is_claimed)
      continue;
    bool pending = false;
    for (uint32_t i = 0; i < UHF_TRANSFERS; i++)
      pending |= s_transfers[i].kind == kind && s_transfers[i].is_pending;
    if (pending) {
      (void)usb_host_endpoint_halt(s_device, s_interfaces[kind].endpoint);
      (void)usb_host_endpoint_flush(s_device, s_interfaces[kind].endpoint);
      has_pending = true;
    }
  }
  if (has_pending) {
    handle_events(UHF_USB_WAIT_MS);
    for (uint32_t i = 0; i < UHF_TRANSFERS; i++)
      if (s_transfers[i].is_pending)
        return ESP_ERR_NOT_FINISHED;
  }
  for (uint8_t kind = 0; kind < USB_UHF_REPORT_COUNT; kind++) {
    if (s_interfaces[kind].is_claimed) {
      esp_err_t err = usb_host_interface_release(s_client, s_device, s_interfaces[kind].number);
      if (err != ESP_OK)
        return err;
      s_interfaces[kind].is_claimed = false;
    }
  }
  if (s_device != NULL) {
    esp_err_t err = usb_host_device_close(s_client, s_device);
    if (err != ESP_OK)
      return err;
    s_device = NULL;
  }
  for (uint32_t i = 0; i < UHF_TRANSFERS; i++)
    s_transfers[i].is_ready = false;
  s_is_gone = false;
  reset_queue();
  return ESP_OK;
}

static void reset_queue(void) {
  atomic_fetch_add(&s_generation, 1);
  s_queue_head = s_queue_count = 0;
}

static void handle_events(uint32_t wait_ms) {
  if (s_client != NULL)
    usb_host_client_handle_events(s_client, pdMS_TO_TICKS(wait_ms));
}
