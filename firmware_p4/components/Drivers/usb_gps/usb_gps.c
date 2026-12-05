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

#include "usb_gps.h"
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
#include "sys_prio.h"
#define GPS_VID         0x1546U
#define GPS_PID         0x01a7U
#define GPS_QUEUE_DEPTH 16U
#define GPS_STACK_BYTES 6144U
#define GPS_USB_WAIT_MS 100U
#define GPS_STOP_MS     3000U
static const char *TAG = "USB_GPS";
typedef struct {
  uint32_t generation;
  uint16_t length;
  uint8_t bytes[USB_GPS_BLOCK_BYTES];
} gps_block_t;
typedef struct {
  uint8_t address, interface;
} gps_device_t;
static QueueHandle_t s_rx, s_devices;
static StaticQueue_t s_rx_control, s_devices_control;
static uint8_t *s_storage;
static gps_device_t s_device_storage;
static cdc_acm_dev_hdl_t s_device;
static bool s_host, s_cdc;
static atomic_bool s_stopping, s_daemon_done, s_disconnected, s_connected;
static atomic_uint s_generation, s_dropped;
static atomic_int s_error;
static atomic_uint s_devices_seen, s_receivers_seen, s_opens, s_packets, s_bytes;
static atomic_uint s_vid, s_pid;
static atomic_int s_open_error;

static bool allow_enumeration(const usb_device_desc_t *descriptor, uint8_t *configuration) {
  (void)descriptor;
  (void)configuration;
  // With the SDK enumeration filter enabled, a NULL callback rejects every device.
  // Enumerate first; detected() restricts the CDC driver to the supported receiver.
  return true;
}
static void daemon(void *arg) {
  (void)arg;
  while (!atomic_load(&s_stopping)) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(pdMS_TO_TICKS(GPS_USB_WAIT_MS), &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
  atomic_store(&s_daemon_done, true);
  vTaskDeleteWithCaps(NULL);
}
static void detected(usb_device_handle_t dev) {
  const usb_device_desc_t *d;
  const usb_config_desc_t *c;
  usb_device_info_t info;
  if (usb_host_get_device_descriptor(dev, &d) != ESP_OK)
    return;
  atomic_fetch_add(&s_devices_seen, 1);
  atomic_store(&s_vid, d->idVendor);
  atomic_store(&s_pid, d->idProduct);
  if (d->idVendor != GPS_VID || d->idProduct != GPS_PID ||
      usb_host_get_active_config_descriptor(dev, &c) != ESP_OK ||
      usb_host_device_info(dev, &info) != ESP_OK)
    return;
  atomic_fetch_add(&s_receivers_seen, 1);
  const uint8_t *bytes = (const uint8_t *)c;
  for (size_t p = c->bLength; p + 2 <= c->wTotalLength;) {
    uint8_t size = bytes[p];
    if (size < 2 || size > c->wTotalLength - p)
      return;
    if (bytes[p + 1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && size >= sizeof(usb_intf_desc_t) &&
        bytes[p + 5] == 2 && bytes[p + 6] == 2 && bytes[p + 3] == 0) {
      gps_device_t found = {.address = info.dev_addr, .interface = bytes[p + 2]};
      xQueueOverwrite(s_devices, &found);
      ESP_LOGI(TAG, "u-blox 7 detected: address=%u CDC=%u", found.address, found.interface);
      return;
    }
    p += size;
  }
}
static bool received(const uint8_t *data, size_t len, void *arg) {
  (void)arg;
  atomic_fetch_add(&s_packets, 1);
  atomic_fetch_add(&s_bytes, len);
  while (len) {
    gps_block_t block = {.generation = atomic_load(&s_generation)};
    block.length = len > USB_GPS_BLOCK_BYTES ? USB_GPS_BLOCK_BYTES : len;
    memcpy(block.bytes, data, block.length);
    if (xQueueSend(s_rx, &block, 0) != pdTRUE) {
      atomic_fetch_add(&s_dropped, 1);
      atomic_fetch_add(&s_generation, 1);
      xQueueReset(s_rx);
      return true;
    }
    len -= block.length;
    data += block.length;
  }
  return true;
}
static void event(const cdc_acm_host_dev_event_data_t *ev, void *arg) {
  (void)arg;
  if (ev->type == CDC_ACM_HOST_DEVICE_DISCONNECTED || ev->type == CDC_ACM_HOST_ERROR) {
    atomic_store(&s_connected, false);
    atomic_store(&s_disconnected, true);
    atomic_fetch_add(&s_generation, 1);
    xQueueReset(s_rx);
    if (ev->type == CDC_ACM_HOST_ERROR)
      atomic_store(&s_error, ESP_FAIL);
  }
}
esp_err_t usb_gps_start(void) {
  if (s_host || s_storage)
    return ESP_ERR_INVALID_STATE;
  s_storage =
      heap_caps_malloc(GPS_QUEUE_DEPTH * sizeof(gps_block_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_storage) {
    ESP_LOGE(TAG, "Receive buffer allocation failed");
    return ESP_ERR_NO_MEM;
  }
  s_rx = xQueueCreateStatic(GPS_QUEUE_DEPTH, sizeof(gps_block_t), s_storage, &s_rx_control);
  s_devices =
      xQueueCreateStatic(1, sizeof(gps_device_t), (uint8_t *)&s_device_storage, &s_devices_control);
  atomic_store(&s_stopping, false);
  atomic_store(&s_daemon_done, false);
  atomic_store(&s_disconnected, false);
  atomic_store(&s_connected, false);
  atomic_store(&s_generation, 1);
  atomic_store(&s_dropped, 0);
  atomic_store(&s_error, ESP_OK);
  atomic_store(&s_devices_seen, 0);
  atomic_store(&s_receivers_seen, 0);
  atomic_store(&s_opens, 0);
  atomic_store(&s_packets, 0);
  atomic_store(&s_bytes, 0);
  atomic_store(&s_vid, 0);
  atomic_store(&s_pid, 0);
  atomic_store(&s_open_error, ESP_OK);
  usb_host_config_t config = {.intr_flags = ESP_INTR_FLAG_LEVEL1,
                              .enum_filter_cb = allow_enumeration};
  esp_err_t err = usb_host_install(&config);
  if (err != ESP_OK)
    return err; // Caller owns partial-start teardown.
  s_host = true;
  if (xTaskCreatePinnedToCoreWithCaps(daemon,
                                      "usb_gps_host",
                                      GPS_STACK_BYTES,
                                      NULL,
                                      SYS_PRIO_SERVICE_HI,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    atomic_store(&s_daemon_done, true);
    return ESP_ERR_NO_MEM;
  }
  cdc_acm_host_driver_config_t cdc = {.driver_task_stack_size = GPS_STACK_BYTES,
                                      .driver_task_priority = SYS_PRIO_SERVICE_HI,
                                      .xCoreID = SYS_CORE_RADIO,
                                      .new_dev_cb = detected};
  err = cdc_acm_host_install(&cdc);
  s_cdc = err == ESP_OK;
  return err;
}
esp_err_t usb_gps_poll(void) {
  if (!s_cdc)
    return ESP_ERR_INVALID_STATE;
  if (atomic_exchange(&s_disconnected, false) && s_device) {
    esp_err_t err = cdc_acm_host_close(s_device);
    if (err != ESP_OK) {
      atomic_store(&s_disconnected, true);
      return err;
    }
    s_device = NULL;
  }
  esp_err_t err = atomic_exchange(&s_error, ESP_OK);
  if (err != ESP_OK)
    return err;
  gps_device_t found;
  if (s_device || xQueueReceive(s_devices, &found, 0) != pdTRUE)
    return ESP_OK;
  atomic_fetch_add(&s_generation, 1);
  xQueueReset(s_rx);
  cdc_acm_host_open_config_t config = {.vid = GPS_VID,
                                       .pid = GPS_PID,
                                       .dev_addr = found.address,
                                       .interface_idx = found.interface,
                                       .connection_timeout_ms = GPS_USB_WAIT_MS,
                                       .in_buffer_size = USB_GPS_BLOCK_BYTES,
                                       .out_buffer_size = 0,
                                       .data_cb = received,
                                       .event_cb = event};
  err = cdc_acm_host_open(&config, &s_device);
  atomic_store(&s_open_error, err);
  if (err == ESP_OK) {
    atomic_fetch_add(&s_opens, 1);
    // Native USB NMEA is independent of UART baud. No UBX/baud/flash commands.
    atomic_store(&s_connected, !atomic_load(&s_disconnected));
    ESP_LOGI(TAG, "u-blox 7 NMEA receive ready");
  }
  return err;
}
size_t usb_gps_read(uint8_t out[USB_GPS_BLOCK_BYTES], uint32_t *generation) {
  gps_block_t block;
  if (!out || !generation || !s_rx || xQueueReceive(s_rx, &block, 0) != pdTRUE)
    return 0;
  *generation = block.generation;
  memcpy(out, block.bytes, block.length);
  return block.length;
}
void usb_gps_get_status(usb_gps_status_t *out) {
  *out = (usb_gps_status_t){.connected = atomic_load(&s_connected),
                            .generation = atomic_load(&s_generation),
                            .dropped = atomic_load(&s_dropped),
                            .vid = atomic_load(&s_vid),
                            .pid = atomic_load(&s_pid),
                            .devices_seen = atomic_load(&s_devices_seen),
                            .receivers_seen = atomic_load(&s_receivers_seen),
                            .opens = atomic_load(&s_opens),
                            .packets = atomic_load(&s_packets),
                            .bytes = atomic_load(&s_bytes),
                            .open_error = atomic_load(&s_open_error)};
}
esp_err_t usb_gps_stop(void) {
  atomic_store(&s_connected, false);
  if (s_device) {
    esp_err_t err = cdc_acm_host_close(s_device);
    if (err != ESP_OK)
      return err;
    s_device = NULL;
  }
  if (s_cdc) {
    esp_err_t err = cdc_acm_host_uninstall();
    if (err != ESP_OK)
      return err;
    s_cdc = false;
  }
  if (s_host) {
    for (unsigned wait = 0; wait < GPS_STOP_MS; wait += GPS_USB_WAIT_MS) {
      usb_host_device_free_all();
      usb_host_lib_info_t info;
      if (usb_host_lib_info(&info) == ESP_OK && info.num_devices == 0)
        break;
      vTaskDelay(pdMS_TO_TICKS(GPS_USB_WAIT_MS));
    }
    usb_host_lib_info_t info;
    if (usb_host_lib_info(&info) != ESP_OK || info.num_devices != 0)
      return ESP_ERR_TIMEOUT;
    atomic_store(&s_stopping, true);
    while (!atomic_load(&s_daemon_done))
      vTaskDelay(1);
    esp_err_t err = usb_host_uninstall();
    if (err != ESP_OK)
      return err;
    s_host = false;
  }
  if (s_rx)
    vQueueDelete(s_rx);
  if (s_devices)
    vQueueDelete(s_devices);
  s_rx = s_devices = NULL;
  free(s_storage);
  s_storage = NULL;
  return ESP_OK;
}
