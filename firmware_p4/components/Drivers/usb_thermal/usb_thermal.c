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

#include "usb_thermal.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "usb/vcp_ch34x.h"

#include "sys_prio.h"

#define THERMAL_QUEUE_DEPTH           32U
#define THERMAL_STACK_BYTES           6144U
#define THERMAL_USB_WAIT_MS           100U
#define THERMAL_STOP_MS               3000U
#define THERMAL_IN_BYTES              2048U
#define THERMAL_BAUD_RATE             460800U
#define THERMAL_DATA_BITS             8U
#define THERMAL_INTERFACE             0U
#define THERMAL_VENDOR_CLASS          0xFFU
#define THERMAL_MIN_ENDPOINTS         2U
#define THERMAL_DESC_MIN_BYTES        2U
#define THERMAL_DESC_INTERFACE_OFFSET 2U
#define THERMAL_DESC_ALT_OFFSET       3U
#define THERMAL_DESC_ENDPOINTS_OFFSET 4U
#define THERMAL_DESC_CLASS_OFFSET     5U

static const char *TAG = "USB_THERMAL";

typedef struct {
  uint32_t generation;
  uint16_t length;
  uint8_t bytes[USB_THERMAL_BLOCK_BYTES];
} usb_thermal_block_t;

static QueueHandle_t s_rx, s_devices;
static StaticQueue_t s_rx_control, s_devices_control;
static uint8_t *s_storage;
static uint8_t s_device_storage;
static cdc_acm_dev_hdl_t s_device;
static bool s_has_host, s_has_cdc, s_is_cdc_draining;
static atomic_bool s_requires_restart;
static atomic_bool s_is_stopping, s_is_daemon_done, s_is_disconnected, s_is_connected;
static atomic_uint s_generation, s_dropped, s_devices_seen, s_opens, s_packets, s_bytes;
static atomic_uint s_vid, s_pid;
static atomic_int s_error, s_open_error;

static bool allow_enumeration(const usb_device_desc_t *descriptor, uint8_t *configuration);
static void daemon(void *arg);
static void detected(usb_device_handle_t device);
static bool received(const uint8_t *data, size_t length, void *arg);
static void event(const cdc_acm_host_dev_event_data_t *ev, void *arg);

esp_err_t usb_thermal_start(void) {
  if (s_has_host || s_storage != NULL || atomic_load(&s_requires_restart))
    return ESP_ERR_INVALID_STATE;
  s_storage = heap_caps_malloc(THERMAL_QUEUE_DEPTH * sizeof(usb_thermal_block_t),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_storage == NULL) {
    ESP_LOGE(TAG, "Cannot allocate receive queue");
    return ESP_ERR_NO_MEM;
  }
  s_rx = xQueueCreateStatic(
      THERMAL_QUEUE_DEPTH, sizeof(usb_thermal_block_t), s_storage, &s_rx_control);
  s_devices = xQueueCreateStatic(1, sizeof(uint8_t), &s_device_storage, &s_devices_control);
  if (s_rx == NULL || s_devices == NULL) {
    ESP_LOGE(TAG, "Cannot initialize receive queues");
    return ESP_ERR_NO_MEM;
  }
  atomic_store(&s_is_stopping, false);
  atomic_store(&s_is_daemon_done, true);
  atomic_store(&s_is_disconnected, false);
  atomic_store(&s_is_connected, false);
  atomic_store(&s_generation, 1);
  atomic_store(&s_dropped, 0);
  atomic_store(&s_devices_seen, 0);
  atomic_store(&s_opens, 0);
  atomic_store(&s_packets, 0);
  atomic_store(&s_bytes, 0);
  atomic_store(&s_vid, 0);
  atomic_store(&s_pid, 0);
  atomic_store(&s_error, ESP_OK);
  atomic_store(&s_open_error, ESP_OK);
  usb_host_config_t config = {.intr_flags = ESP_INTR_FLAG_LEVEL1,
                              .enum_filter_cb = allow_enumeration};
  esp_err_t err = usb_host_install(&config);
  if (err != ESP_OK)
    return err;
  s_has_host = true;
  atomic_store(&s_is_daemon_done, false);
  if (xTaskCreatePinnedToCoreWithCaps(daemon,
                                      "thermal_usb",
                                      THERMAL_STACK_BYTES,
                                      NULL,
                                      SYS_PRIO_SERVICE_HI,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    atomic_store(&s_is_daemon_done, true);
    ESP_LOGE(TAG, "Cannot create USB event worker");
    return ESP_ERR_NO_MEM;
  }
  cdc_acm_host_driver_config_t cdc = {.driver_task_stack_size = THERMAL_STACK_BYTES,
                                      .driver_task_priority = SYS_PRIO_SERVICE_HI,
                                      .xCoreID = SYS_CORE_RADIO,
                                      .new_dev_cb = detected};
  err = cdc_acm_host_install(&cdc);
  s_has_cdc = err == ESP_OK;
  return err;
}

esp_err_t usb_thermal_poll(void) {
  if (!s_has_cdc)
    return ESP_ERR_INVALID_STATE;
  if (atomic_exchange(&s_is_disconnected, false) && s_device != NULL) {
    esp_err_t err = cdc_acm_host_close(s_device);
    if (err != ESP_OK) {
      atomic_store(&s_is_disconnected, true);
      return err;
    }
    s_device = NULL;
  }
  esp_err_t err = atomic_exchange(&s_error, ESP_OK);
  if (err != ESP_OK)
    return err;
  uint8_t interface;
  if (s_device != NULL || xQueueReceive(s_devices, &interface, 0) != pdTRUE)
    return ESP_OK;
  atomic_fetch_add(&s_generation, 1);
  xQueueReset(s_rx);
  cdc_acm_host_device_config_t config = {.connection_timeout_ms = THERMAL_USB_WAIT_MS,
                                         .in_buffer_size = THERMAL_IN_BYTES,
                                         .out_buffer_size = 0,
                                         .data_cb = received,
                                         .event_cb = event};
  err = ch34x_vcp_open(USB_THERMAL_PID, interface, &config, &s_device);
  if (err == ESP_OK) {
    cdc_acm_line_coding_t line = {.dwDTERate = THERMAL_BAUD_RATE,
                                  .bCharFormat = 0,
                                  .bParityType = 0,
                                  .bDataBits = THERMAL_DATA_BITS};
    err = cdc_acm_host_line_coding_set(s_device, &line);
    if (err == ESP_OK)
      err = cdc_acm_host_set_control_line_state(s_device, false, false);
  }
  atomic_store(&s_open_error, err);
  if (err != ESP_OK)
    return err;
  atomic_fetch_add(&s_opens, 1);
  atomic_store(&s_is_connected, !atomic_load(&s_is_disconnected));
  ESP_LOGI(TAG, "CH340 thermal stream open at %u baud", THERMAL_BAUD_RATE);
  return ESP_OK;
}

size_t usb_thermal_read(uint8_t out_bytes[USB_THERMAL_BLOCK_BYTES], uint32_t *out_generation) {
  usb_thermal_block_t block;
  if (out_bytes == NULL || out_generation == NULL || s_rx == NULL ||
      xQueueReceive(s_rx, &block, 0) != pdTRUE)
    return 0;
  *out_generation = block.generation;
  memcpy(out_bytes, block.bytes, block.length);
  return block.length;
}

void usb_thermal_get_status(usb_thermal_status_t *out_status) {
  if (out_status == NULL)
    return;
  *out_status = (usb_thermal_status_t){.is_connected = atomic_load(&s_is_connected),
                                       .requires_restart = atomic_load(&s_requires_restart),
                                       .generation = atomic_load(&s_generation),
                                       .dropped = atomic_load(&s_dropped),
                                       .devices_seen = atomic_load(&s_devices_seen),
                                       .opens = atomic_load(&s_opens),
                                       .packets = atomic_load(&s_packets),
                                       .bytes = atomic_load(&s_bytes),
                                       .vid = atomic_load(&s_vid),
                                       .pid = atomic_load(&s_pid),
                                       .open_error = atomic_load(&s_open_error)};
}

esp_err_t usb_thermal_stop(void) {
  atomic_store(&s_is_connected, false);
  if (s_device != NULL) {
    esp_err_t err = cdc_acm_host_close(s_device);
    if (err != ESP_OK)
      return err;
    s_device = NULL;
  }
  if (s_has_cdc) {
    esp_err_t err = cdc_acm_host_uninstall();
    if (err == ESP_ERR_NOT_FINISHED) {
      // SDK 2.4 already nulled its global. Repeating uninstall cannot finish it.
      s_has_cdc = false;
      s_is_cdc_draining = true;
      atomic_store(&s_requires_restart, true);
      atomic_store(&s_open_error, err);
      ESP_LOGE(TAG, "CDC teardown timed out; draining client, restart required");
    } else if (err != ESP_OK) {
      return err;
    } else {
      s_has_cdc = false;
    }
  }
  if (s_is_cdc_draining) {
    usb_host_lib_info_t info;
    if (usb_host_lib_info(&info) != ESP_OK || info.num_clients != 0)
      return ESP_ERR_NOT_FINISHED;
    s_is_cdc_draining = false;
  }
  if (s_has_host) {
    for (uint32_t wait = 0; wait < THERMAL_STOP_MS; wait += THERMAL_USB_WAIT_MS) {
      usb_host_device_free_all();
      usb_host_lib_info_t info;
      if (usb_host_lib_info(&info) == ESP_OK && info.num_devices == 0)
        break;
      vTaskDelay(pdMS_TO_TICKS(THERMAL_USB_WAIT_MS));
    }
    usb_host_lib_info_t info;
    if (usb_host_lib_info(&info) != ESP_OK || info.num_devices != 0)
      return ESP_ERR_TIMEOUT;
    atomic_store(&s_is_stopping, true);
    while (!atomic_load(&s_is_daemon_done))
      vTaskDelay(1);
    esp_err_t err = usb_host_uninstall();
    if (err != ESP_OK)
      return err;
    s_has_host = false;
  }
  if (s_rx != NULL)
    vQueueDelete(s_rx);
  if (s_devices != NULL)
    vQueueDelete(s_devices);
  s_rx = s_devices = NULL;
  free(s_storage);
  s_storage = NULL;
  return ESP_OK;
}

static bool allow_enumeration(const usb_device_desc_t *descriptor, uint8_t *configuration) {
  (void)descriptor;
  (void)configuration;
  // The enabled SDK enumeration filter rejects devices without this callback.
  return true;
}

static void daemon(void *arg) {
  (void)arg;
  while (!atomic_load(&s_is_stopping)) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(pdMS_TO_TICKS(THERMAL_USB_WAIT_MS), &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
  atomic_store(&s_is_daemon_done, true);
  vTaskDeleteWithCaps(NULL);
}

static void detected(usb_device_handle_t device) {
  const usb_device_desc_t *descriptor;
  const usb_config_desc_t *config;
  if (usb_host_get_device_descriptor(device, &descriptor) != ESP_OK)
    return;
  atomic_fetch_add(&s_devices_seen, 1);
  atomic_store(&s_vid, descriptor->idVendor);
  atomic_store(&s_pid, descriptor->idProduct);
  if (descriptor->idVendor != USB_THERMAL_VID || descriptor->idProduct != USB_THERMAL_PID ||
      usb_host_get_active_config_descriptor(device, &config) != ESP_OK)
    return;
  const uint8_t *bytes = (const uint8_t *)config;
  for (size_t offset = config->bLength; offset + THERMAL_DESC_MIN_BYTES <= config->wTotalLength;) {
    uint8_t size = bytes[offset];
    if (size < THERMAL_DESC_MIN_BYTES || size > config->wTotalLength - offset)
      return;
    if (bytes[offset + 1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && size >= sizeof(usb_intf_desc_t) &&
        bytes[offset + THERMAL_DESC_CLASS_OFFSET] == THERMAL_VENDOR_CLASS &&
        bytes[offset + THERMAL_DESC_ALT_OFFSET] == 0 &&
        bytes[offset + THERMAL_DESC_ENDPOINTS_OFFSET] >= THERMAL_MIN_ENDPOINTS &&
        bytes[offset + THERMAL_DESC_INTERFACE_OFFSET] == THERMAL_INTERFACE) {
      uint8_t interface = THERMAL_INTERFACE;
      xQueueOverwrite(s_devices, &interface);
      ESP_LOGI(TAG, "Supported thermal USB bridge detected");
      return;
    }
    offset += size;
  }
}

static bool received(const uint8_t *data, size_t length, void *arg) {
  (void)arg;
  atomic_fetch_add(&s_packets, 1);
  atomic_fetch_add(&s_bytes, length);
  while (length != 0) {
    usb_thermal_block_t block = {.generation = atomic_load(&s_generation)};
    block.length = length > USB_THERMAL_BLOCK_BYTES ? USB_THERMAL_BLOCK_BYTES : length;
    memcpy(block.bytes, data, block.length);
    if (xQueueSend(s_rx, &block, 0) != pdTRUE) {
      atomic_fetch_add(&s_dropped, 1);
      atomic_fetch_add(&s_generation, 1);
      xQueueReset(s_rx);
      return true;
    }
    length -= block.length;
    data += block.length;
  }
  return true;
}

static void event(const cdc_acm_host_dev_event_data_t *ev, void *arg) {
  (void)arg;
  if (ev->type == CDC_ACM_HOST_DEVICE_DISCONNECTED || ev->type == CDC_ACM_HOST_ERROR) {
    atomic_store(&s_is_connected, false);
    atomic_store(&s_is_disconnected, true);
    atomic_fetch_add(&s_generation, 1);
    xQueueReset(s_rx);
    if (ev->type == CDC_ACM_HOST_ERROR)
      atomic_store(&s_error, ESP_FAIL);
  }
}
