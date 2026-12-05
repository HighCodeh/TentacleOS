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

#include "rtl_sdr_usb.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "sys_prio.h"
#define USB_BUFFERS      8U
#define EVENT_WAIT_MS    10U
#define CONTROL_WAIT_US  1000000LL
#define DRAIN_WAIT_US    2000000LL
#define USB_STACK        6144U
#define VID_REALTEK      0x0bdaU
#define PID_RTL2832      0x2832U
#define PID_RTL2838      0x2838U
#define ENDPOINT_IQ      0x81U
#define CONTROL_CAPACITY 512U
#define SETUP_SIZE       8U
static const char *TAG = "RTL_USB";
static usb_host_client_handle_t s_client;
static usb_device_handle_t s_device;
static usb_transfer_t *s_control, *s_bulk[USB_BUFFERS];
static bool s_pending[USB_BUFFERS], s_ready[USB_BUFFERS], s_control_pending;
static bool s_installed, s_claimed, s_streaming, s_gone;
static uint8_t s_address;
static unsigned s_read;
static atomic_bool s_daemon_stop, s_daemon_done;
static void daemon(void *unused) {
  (void)unused;
  while (!atomic_load(&s_daemon_stop)) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(pdMS_TO_TICKS(EVENT_WAIT_MS), &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
  atomic_store(&s_daemon_done, true);
  vTaskDeleteWithCaps(NULL);
}
static void event(const usb_host_client_event_msg_t *e, void *unused) {
  (void)unused;
  if (e->event == USB_HOST_CLIENT_EVENT_NEW_DEV && !s_device)
    s_address = e->new_dev.address;
  if (e->event == USB_HOST_CLIENT_EVENT_DEV_GONE && e->dev_gone.dev_hdl == s_device)
    s_gone = true;
}
static void completed(usb_transfer_t *x) {
  if (x == s_control) {
    s_control_pending = false;
    return;
  }
  unsigned index = (unsigned)(uintptr_t)x->context;
  if (index < USB_BUFFERS) {
    s_pending[index] = false;
    s_ready[index] = true;
  }
}
static void events(unsigned ms) {
  if (s_client)
    usb_host_client_handle_events(s_client, pdMS_TO_TICKS(ms));
}
esp_err_t rtl_sdr_usb_start(void) {
  if (s_installed)
    return ESP_ERR_INVALID_STATE;
  s_address = 0;
  s_device = NULL;
  s_gone = false;
  s_claimed = false;
  s_read = 0;
  s_streaming = false;
  atomic_store(&s_daemon_stop, false);
  atomic_store(&s_daemon_done, true);
  usb_host_config_t config = {.intr_flags = ESP_INTR_FLAG_LEVEL1};
  esp_err_t ret = usb_host_install(&config);
  if (ret != ESP_OK)
    return ret;
  s_installed = true;
  atomic_store(&s_daemon_done, false);
  if (xTaskCreatePinnedToCoreWithCaps(daemon,
                                      "rtl_usb",
                                      USB_STACK,
                                      NULL,
                                      SYS_PRIO_SERVICE_HI,
                                      NULL,
                                      SYS_CORE_RADIO,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    atomic_store(&s_daemon_done, true);
    return ESP_ERR_NO_MEM;
  }
  usb_host_client_config_t client = {
      .is_synchronous = false,
      .max_num_event_msg = 8,
      .async = {.client_event_callback = event, .callback_arg = NULL}};
  ret = usb_host_client_register(&client, &s_client);
  if (ret != ESP_OK)
    return ret;
  ret = usb_host_transfer_alloc(CONTROL_CAPACITY, 0, &s_control);
  if (ret != ESP_OK)
    return ret;
  for (unsigned i = 0; i < USB_BUFFERS; i++) {
    ret = usb_host_transfer_alloc(RTL_SDR_USB_BLOCK, 0, &s_bulk[i]);
    if (ret != ESP_OK)
      return ret;
    s_pending[i] = false;
    s_ready[i] = false;
  }
  ESP_LOGI(TAG, "Host allocated %u I/Q buffers in USB DMA-capable memory", USB_BUFFERS);
  return ESP_OK;
}
esp_err_t rtl_sdr_usb_poll(void) {
  events(0);
  if (s_gone)
    return ESP_ERR_NOT_FOUND;
  if (s_device || !s_address)
    return ESP_OK;
  uint8_t address = s_address;
  s_address = 0;
  esp_err_t ret = usb_host_device_open(s_client, address, &s_device);
  if (ret != ESP_OK)
    return ret;
  const usb_device_desc_t *desc = NULL;
  ret = usb_host_get_device_descriptor(s_device, &desc);
  if (ret != ESP_OK)
    return ret;
  if (desc->idVendor != VID_REALTEK ||
      (desc->idProduct != PID_RTL2832 && desc->idProduct != PID_RTL2838)) {
    ESP_LOGW(TAG, "Unsupported device %04x:%04x", desc->idVendor, desc->idProduct);
    ret = usb_host_device_close(s_client, s_device);
    if (ret == ESP_OK)
      s_device = NULL;
    return ret;
  }
  const usb_config_desc_t *cfg = NULL;
  ret = usb_host_get_active_config_descriptor(s_device, &cfg);
  if (ret != ESP_OK)
    return ret;
  bool match = false, in_interface = false;
  const uint8_t *raw = (const uint8_t *)cfg;
  for (size_t offset = cfg->bLength; offset + 2 <= cfg->wTotalLength;) {
    uint8_t size = raw[offset];
    if (size < 2 || size > cfg->wTotalLength - offset)
      return ESP_ERR_INVALID_RESPONSE;
    if (raw[offset + 1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && size >= 9)
      in_interface = raw[offset + 2] == 0 && raw[offset + 3] == 0;
    if (in_interface && raw[offset + 1] == USB_B_DESCRIPTOR_TYPE_ENDPOINT && size >= 7 &&
        raw[offset + 2] == ENDPOINT_IQ && (raw[offset + 3] & 3) == 2 &&
        ((raw[offset + 4] | (raw[offset + 5] << 8)) == 512))
      match = true;
    offset += size;
  }
  if (!match)
    return ESP_ERR_NOT_SUPPORTED;
  ret = usb_host_interface_claim(s_client, s_device, 0, 0);
  if (ret != ESP_OK)
    return ret;
  s_claimed = true;
  ESP_LOGI(TAG, "RTL2832 USB high-speed bulk endpoint ready");
  return ESP_OK;
}
bool rtl_sdr_usb_connected(void) {
  return s_claimed && !s_gone;
}
int rtl_sdr_usb_control(void *context, const rtl_sdr_control_t *r) {
  (void)context;
  if (!r || !s_claimed || s_gone || s_control_pending || r->length > CONTROL_CAPACITY - SETUP_SIZE)
    return -1;
  usb_setup_packet_t *setup = (usb_setup_packet_t *)s_control->data_buffer;
  *setup = (usb_setup_packet_t){.bmRequestType = r->input ? 0xc0 : 0x40,
                                .bRequest = 0,
                                .wValue = r->value,
                                .wIndex = r->index,
                                .wLength = r->length};
  if (!r->input)
    memcpy(s_control->data_buffer + SETUP_SIZE, r->data, r->length);
  s_control->device_handle = s_device;
  s_control->bEndpointAddress = 0;
  s_control->num_bytes = r->length + SETUP_SIZE;
  s_control->callback = completed;
  s_control_pending = true;
  if (usb_host_transfer_submit_control(s_client, s_control) != ESP_OK) {
    s_control_pending = false;
    return -1;
  }
  int64_t deadline = esp_timer_get_time() + CONTROL_WAIT_US;
  while (s_control_pending && esp_timer_get_time() < deadline)
    events(EVENT_WAIT_MS);
  if (s_control_pending) {
    // Root-port power-off cancels EP0; storage remains owned until callbacks drain.
    usb_host_lib_set_root_port_power(false);
    s_gone = true;
    return -1;
  }
  if (s_control->status != USB_TRANSFER_STATUS_COMPLETED ||
      s_control->actual_num_bytes != r->length + SETUP_SIZE)
    return -1;
  if (r->input)
    memcpy(r->data, s_control->data_buffer + SETUP_SIZE, r->length);
  return r->length;
}
static esp_err_t submit(unsigned i) {
  usb_transfer_t *x = s_bulk[i];
  x->device_handle = s_device;
  x->bEndpointAddress = ENDPOINT_IQ;
  x->num_bytes = RTL_SDR_USB_BLOCK;
  x->callback = completed;
  x->context = (void *)(uintptr_t)i;
  s_pending[i] = true;
  s_ready[i] = false;
  esp_err_t ret = usb_host_transfer_submit(x);
  if (ret != ESP_OK)
    s_pending[i] = false;
  return ret;
}
esp_err_t rtl_sdr_usb_stream(bool enabled) {
  if (!enabled) {
    s_streaming = false;
    bool pending = false;
    for (unsigned i = 0; i < USB_BUFFERS; i++)
      pending |= s_pending[i];
    if (pending && s_device) {
      (void)usb_host_endpoint_halt(s_device, ENDPOINT_IQ);
      (void)usb_host_endpoint_flush(s_device, ENDPOINT_IQ);
      int64_t deadline = esp_timer_get_time() + DRAIN_WAIT_US;
      do {
        events(EVENT_WAIT_MS);
        pending = false;
        for (unsigned i = 0; i < USB_BUFFERS; i++)
          pending |= s_pending[i];
      } while (pending && esp_timer_get_time() < deadline);
      if (pending)
        return ESP_ERR_TIMEOUT;
      if (!s_gone) {
        esp_err_t ret = usb_host_endpoint_clear(s_device, ENDPOINT_IQ);
        if (ret != ESP_OK)
          return ret;
      }
    }
    for (unsigned i = 0; i < USB_BUFFERS; i++)
      s_ready[i] = false;
    return ESP_OK;
  }
  if (!s_claimed || s_gone || s_streaming)
    return ESP_ERR_INVALID_STATE;
  s_read = 0;
  s_streaming = true;
  for (unsigned i = 0; i < USB_BUFFERS; i++) {
    esp_err_t ret = submit(i);
    if (ret != ESP_OK)
      return ret;
  }
  return ESP_OK;
}
esp_err_t rtl_sdr_usb_receive(const uint8_t **out, size_t *length) {
  if (!out || !length)
    return ESP_ERR_INVALID_ARG;
  *out = NULL;
  *length = 0;
  events(0);
  if (s_gone)
    return ESP_ERR_NOT_FOUND;
  if (!s_streaming)
    return ESP_ERR_INVALID_STATE;
  if (!s_ready[s_read])
    return ESP_OK;
  usb_transfer_t *x = s_bulk[s_read];
  if (x->status != USB_TRANSFER_STATUS_COMPLETED)
    return ESP_FAIL;
  if (x->actual_num_bytes < 0 || (unsigned)x->actual_num_bytes > RTL_SDR_USB_BLOCK ||
      (x->actual_num_bytes & 1))
    return ESP_ERR_INVALID_SIZE;
  *out = x->data_buffer;
  *length = x->actual_num_bytes;
  return ESP_OK;
}
esp_err_t rtl_sdr_usb_consume(void) {
  if (!s_streaming || !s_ready[s_read])
    return ESP_ERR_INVALID_STATE;
  esp_err_t ret = submit(s_read);
  if (ret == ESP_OK)
    s_read = (s_read + 1) % USB_BUFFERS;
  return ret;
}
esp_err_t rtl_sdr_usb_stop(void) {
  if (!s_installed)
    return ESP_OK;
  if (s_control_pending) {
    usb_host_lib_set_root_port_power(false);
    events(EVENT_WAIT_MS);
    if (s_control_pending)
      return ESP_ERR_NOT_FINISHED;
  }
  esp_err_t ret = rtl_sdr_usb_stream(false);
  if (ret != ESP_OK)
    return ret;
  if (s_claimed) {
    ret = usb_host_interface_release(s_client, s_device, 0);
    if (ret != ESP_OK)
      return ret;
    s_claimed = false;
  }
  if (s_device) {
    ret = usb_host_device_close(s_client, s_device);
    if (ret != ESP_OK)
      return ret;
    s_device = NULL;
  }
  if (s_client) {
    ret = usb_host_client_deregister(s_client);
    if (ret != ESP_OK)
      return ret;
    s_client = NULL;
  }
  usb_host_transfer_free(s_control);
  s_control = NULL;
  for (unsigned i = 0; i < USB_BUFFERS; i++) {
    usb_host_transfer_free(s_bulk[i]);
    s_bulk[i] = NULL;
  }
  usb_host_device_free_all();
  usb_host_lib_info_t info;
  if (usb_host_lib_info(&info) != ESP_OK || info.num_devices)
    return ESP_ERR_NOT_FINISHED;
  atomic_store(&s_daemon_stop, true);
  if (!atomic_load(&s_daemon_done))
    return ESP_ERR_NOT_FINISHED;
  ret = usb_host_uninstall();
  if (ret == ESP_OK)
    s_installed = false;
  return ret;
}
