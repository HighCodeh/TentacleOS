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

#include "usb_app_host.h"
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "usb/usb_host.h"
#define HOST_INTERFACES           256U
#define HOST_ENDPOINTS            32U
#define HOST_EVENT_QUEUE          8U
#define HOST_SETUP_BYTES          8U
#define HOST_ENDPOINT_IN          0x80U
#define HOST_ENDPOINT_NUMBER      0x0fU
#define HOST_DESCRIPTOR_INTERFACE 4U
#define HOST_DESCRIPTOR_ENDPOINT  5U
#define HOST_REQUEST_TYPE_MASK    0x60U
#define HOST_SET_ADDRESS          5U
#define HOST_SET_CONFIGURATION    9U
#define HOST_SET_INTERFACE        11U
#define HOST_DESCRIPTOR_LIMIT     TOS_USB_MAX_BYTES
#define HOST_TIMEOUT_DEFAULT_MS   1000U
#define HOST_US_PER_MS            1000LL
static const char *TAG = "USB_APP_HOST";
typedef struct {
  usb_device_handle_t handle;
  uint32_t id;
  bool gone;
  uint8_t claimed[HOST_INTERFACES], alternate[HOST_INTERFACES];
  uint16_t mps[HOST_ENDPOINTS];
  uint8_t type[HOST_ENDPOINTS], interface[HOST_ENDPOINTS];
} usb_app_device_t;
typedef struct {
  uint32_t id;
  tos_usb_request_t request;
  tos_usb_result_t result;
  usb_transfer_t *transfer;
  uint8_t *data;
  bool done, submitted, cancel, cancel_sent;
  int64_t deadline;
} usb_app_job_t;
struct usb_app_host {
  usb_host_client_handle_t client;
  bool installed, stopping;
  esp_err_t fatal;
  uint32_t next_device, next_job;
  tos_usb_config_t config;
  usb_app_device_t devices[TOS_USB_MAX_DEVICES];
  usb_app_job_t jobs[TOS_USB_MAX_JOBS];
};
/* Enumeration runs in the library event pump; only one exclusive owner exists. */
static usb_app_host_t *s_enumerating;
static uint16_t read_le16(const uint8_t *p) {
  return p[0] | ((uint16_t)p[1] << 8);
}
static unsigned endpoint_index(uint8_t endpoint) {
  return (endpoint & HOST_ENDPOINT_NUMBER) + ((endpoint & HOST_ENDPOINT_IN) ? 16U : 0U);
}
static usb_app_device_t *find_device(usb_app_host_t *host, uint32_t id) {
  for (unsigned i = 0; i < TOS_USB_MAX_DEVICES; ++i)
    if (id && host->devices[i].id == id)
      return &host->devices[i];
  return NULL;
}
static usb_app_job_t *find_job(usb_app_host_t *host, uint32_t id) {
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i)
    if (id && host->jobs[i].id == id)
      return &host->jobs[i];
  return NULL;
}
static bool device_busy(usb_app_host_t *host, uint32_t id) {
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i)
    if (host->jobs[i].submitted && !host->jobs[i].done && host->jobs[i].request.device == id)
      return true;
  return false;
}
static bool select_configuration(const usb_device_desc_t *desc, uint8_t *out_value) {
  usb_app_host_t *host = s_enumerating;
  if (host && host->config.configuration && desc->idVendor == host->config.filter_vid &&
      desc->idProduct == host->config.filter_pid)
    *out_value = host->config.configuration;
  return true;
}
static void device_event(const usb_host_client_event_msg_t *event, void *context) {
  usb_app_host_t *host = context;
  if (event->event == USB_HOST_CLIENT_EVENT_DEV_GONE)
    for (unsigned i = 0; i < TOS_USB_MAX_DEVICES; ++i)
      if (host->devices[i].handle == event->dev_gone.dev_hdl)
        host->devices[i].gone = true;
}
static void completed(usb_transfer_t *transfer) {
  usb_app_job_t *job = transfer->context;
  job->result.status = job->result.error == ESP_ERR_TIMEOUT ? TOS_USB_TIMED_OUT
                       : job->cancel                        ? TOS_USB_CANCELED
                                                            : (uint32_t)transfer->status;
  job->result.error =
      job->result.error != ESP_OK
          ? job->result.error
          : (transfer->status == USB_TRANSFER_STATUS_COMPLETED && !job->cancel ? ESP_OK : ESP_FAIL);
  unsigned skip = job->request.transfer_type == TOS_USB_CONTROL ? HOST_SETUP_BYTES : 0;
  unsigned actual =
      transfer->actual_num_bytes >= (int)skip ? (unsigned)transfer->actual_num_bytes - skip : 0;
  if (actual > job->request.length) {
    job->result.error = ESP_ERR_INVALID_SIZE;
    job->result.status = TOS_USB_OVERFLOW;
    actual = job->request.length;
  }
  bool input = job->request.transfer_type == TOS_USB_CONTROL
                   ? (job->request.setup[0] & HOST_ENDPOINT_IN) != 0
                   : (job->request.endpoint & HOST_ENDPOINT_IN) != 0;
  job->result.actual_length = actual;
  if (input && actual && job->request.transfer_type != TOS_USB_ISOCHRONOUS)
    memcpy(job->data, transfer->data_buffer + skip, actual);
  if (job->request.transfer_type == TOS_USB_ISOCHRONOUS) {
    job->result.iso_packets = job->request.iso_packets;
    /* Preserve packet offsets, including short packets and gaps. */
    if (input)
      memcpy(job->data, transfer->data_buffer, job->request.length);
    for (unsigned i = 0; i < job->request.iso_packets; ++i) {
      job->result.iso_actual[i] = transfer->isoc_packet_desc[i].actual_num_bytes;
      job->result.iso_status[i] = transfer->isoc_packet_desc[i].status;
    }
  }
  job->done = true;
}
static esp_err_t endpoint_map(usb_app_device_t *device) {
  const usb_config_desc_t *config = NULL;
  esp_err_t error = usb_host_get_active_config_descriptor(device->handle, &config);
  if (error != ESP_OK)
    return error;
  if (config->wTotalLength > HOST_DESCRIPTOR_LIMIT)
    return ESP_ERR_INVALID_SIZE;
  memset(device->mps, 0, sizeof(device->mps));
  const uint8_t *bytes = (const uint8_t *)config;
  bool selected = false;
  uint8_t number = 0;
  for (unsigned offset = 0; offset < config->wTotalLength;) {
    if (config->wTotalLength - offset < 2 || bytes[offset] < 2 ||
        bytes[offset] > config->wTotalLength - offset)
      return ESP_ERR_INVALID_SIZE;
    uint8_t length = bytes[offset], type = bytes[offset + 1];
    if (type == HOST_DESCRIPTOR_INTERFACE && length >= 9) {
      number = bytes[offset + 2];
      selected = device->claimed[number] && device->alternate[number] == bytes[offset + 3];
    } else if (selected && type == HOST_DESCRIPTOR_ENDPOINT && length >= 7) {
      unsigned index = endpoint_index(bytes[offset + 2]);
      device->mps[index] = read_le16(bytes + offset + 4) & 0x7ffU;
      device->type[index] = bytes[offset + 3] & 3U;
      device->interface[index] = number;
    }
    offset += length;
  }
  return ESP_OK;
}
static esp_err_t close_device(usb_app_host_t *host, usb_app_device_t *device) {
  if (device_busy(host, device->id))
    return ESP_ERR_INVALID_STATE;
  for (unsigned i = 0; i < HOST_INTERFACES; ++i)
    if (device->claimed[i]) {
      esp_err_t error = usb_host_interface_release(host->client, device->handle, i);
      if (error != ESP_OK)
        return error;
      device->claimed[i] = false;
    }
  esp_err_t error = usb_host_device_close(host->client, device->handle);
  if (error == ESP_OK)
    memset(device, 0, sizeof(*device));
  return error;
}
static esp_err_t
launch_transfer(usb_app_host_t *host, usb_app_job_t *job, usb_app_device_t *device) {
  tos_usb_request_t *request = &job->request;
  unsigned extra = request->transfer_type == TOS_USB_CONTROL ? HOST_SETUP_BYTES : 0;
  unsigned bytes = request->length;
  if (extra) {
    if (request->endpoint || read_le16(request->setup + 6) != request->length)
      return ESP_ERR_INVALID_ARG;
    if (request->setup[0] & HOST_ENDPOINT_IN) {
      const usb_device_desc_t *descriptor = NULL;
      esp_err_t error = usb_host_get_device_descriptor(device->handle, &descriptor);
      if (error != ESP_OK)
        return error;
      unsigned mps = descriptor->bMaxPacketSize0;
      if (!mps)
        return ESP_ERR_INVALID_SIZE;
      bytes = (bytes + mps - 1) / mps * mps;
    }
    if ((request->setup[0] & HOST_REQUEST_TYPE_MASK) == 0) {
      if (request->setup[1] == HOST_SET_ADDRESS || request->setup[1] == HOST_SET_CONFIGURATION)
        return ESP_ERR_NOT_SUPPORTED;
      if (request->setup[1] == HOST_SET_INTERFACE) {
        unsigned number = read_le16(request->setup + 4), alternate = read_le16(request->setup + 2);
        if (number >= HOST_INTERFACES || !device->claimed[number] ||
            alternate != device->alternate[number] || device_busy(host, device->id))
          return ESP_ERR_INVALID_STATE;
      }
    }
    for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i) {
      usb_app_job_t *other = &host->jobs[i];
      if (other != job && other->submitted && !other->done && other->request.device == device->id &&
          other->request.transfer_type == TOS_USB_CONTROL)
        return ESP_ERR_INVALID_STATE;
    }
  } else {
    unsigned index = endpoint_index(request->endpoint), mps = device->mps[index];
    if (!(request->endpoint & HOST_ENDPOINT_NUMBER) || (request->endpoint & 0x70U) || !mps ||
        device->type[index] != request->transfer_type)
      return ESP_ERR_INVALID_ARG;
    if (request->transfer_type == TOS_USB_ISOCHRONOUS) {
      unsigned total = 0;
      for (unsigned i = 0; i < request->iso_packets; ++i) {
        if (!request->iso_lengths[i] ||
            ((request->endpoint & HOST_ENDPOINT_IN) && request->iso_lengths[i] % mps))
          return ESP_ERR_INVALID_SIZE;
        total += request->iso_lengths[i];
      }
      if (!request->iso_packets || total != bytes)
        return ESP_ERR_INVALID_SIZE;
    } else if (request->endpoint & HOST_ENDPOINT_IN)
      bytes = (bytes + mps - 1) / mps * mps;
  }
  esp_err_t error = usb_host_transfer_alloc(bytes + extra, request->iso_packets, &job->transfer);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "USB transfer allocation failed: %u bytes", bytes + extra);
    return error;
  }
  usb_transfer_t *transfer = job->transfer;
  memset(transfer->data_buffer, 0, transfer->data_buffer_size);
  if (extra)
    memcpy(transfer->data_buffer, request->setup, extra);
  if (request->length)
    memcpy(transfer->data_buffer + extra, job->data, request->length);
  transfer->device_handle = device->handle;
  transfer->bEndpointAddress = request->endpoint;
  transfer->num_bytes = bytes + extra;
  transfer->callback = completed;
  transfer->context = job;
  transfer->flags = request->flags;
  for (unsigned i = 0; i < request->iso_packets; ++i)
    transfer->isoc_packet_desc[i].num_bytes = request->iso_lengths[i];
  error = extra ? usb_host_transfer_submit_control(host->client, transfer)
                : usb_host_transfer_submit(transfer);
  if (error == ESP_OK) {
    job->submitted = true;
    job->deadline = esp_timer_get_time() + (int64_t)request->timeout_ms * HOST_US_PER_MS;
  }
  return error;
}
static void execute(usb_app_host_t *host, usb_app_job_t *job) {
  tos_usb_request_t *request = &job->request;
  esp_err_t error = ESP_OK;
  usb_app_device_t *device = find_device(host, request->device);
  if (request->operation == TOS_USB_OPEN) {
    device = NULL;
    for (unsigned i = 0; i < TOS_USB_MAX_DEVICES; ++i)
      if (!host->devices[i].id) {
        device = &host->devices[i];
        break;
      }
    if (!device || host->next_device == UINT32_MAX) {
      error = ESP_ERR_NO_MEM;
      goto done;
    }
    error = usb_host_device_open(host->client, request->address, &device->handle);
    if (error == ESP_OK) {
      device->id = ++host->next_device;
      job->result.device = device->id;
    }
    goto done;
  }
  if (!device || (device->gone && request->operation != TOS_USB_CLOSE)) {
    error = ESP_ERR_NOT_FOUND;
    goto done;
  }
  job->result.device = device->id;
  switch (request->operation) {
    case TOS_USB_CLOSE:
      error = close_device(host, device);
      break;
    case TOS_USB_DEVICE_DESCRIPTOR: {
      const usb_device_desc_t *desc = NULL;
      error = usb_host_get_device_descriptor(device->handle, &desc);
      if (error == ESP_OK) {
        memcpy(job->data, desc, sizeof(*desc));
        job->result.actual_length = sizeof(*desc);
      }
      break;
    }
    case TOS_USB_CONFIG_DESCRIPTOR: {
      const usb_config_desc_t *desc = NULL;
      error = usb_host_get_active_config_descriptor(device->handle, &desc);
      if (error == ESP_OK) {
        if (desc->wTotalLength > HOST_DESCRIPTOR_LIMIT)
          error = ESP_ERR_INVALID_SIZE;
        else {
          memcpy(job->data, desc, desc->wTotalLength);
          job->result.actual_length = desc->wTotalLength;
        }
      }
      break;
    }
    case TOS_USB_CLAIM:
      if (device->claimed[request->interface_number] || device_busy(host, device->id)) {
        error = ESP_ERR_INVALID_STATE;
        break;
      }
      error = usb_host_interface_claim(
          host->client, device->handle, request->interface_number, request->alternate_setting);
      if (error == ESP_OK) {
        device->claimed[request->interface_number] = true;
        device->alternate[request->interface_number] = request->alternate_setting;
        error = endpoint_map(device);
      }
      break;
    case TOS_USB_RELEASE:
      if (!device->claimed[request->interface_number] || device_busy(host, device->id)) {
        error = ESP_ERR_INVALID_STATE;
        break;
      }
      error = usb_host_interface_release(host->client, device->handle, request->interface_number);
      if (error == ESP_OK) {
        device->claimed[request->interface_number] = false;
        error = endpoint_map(device);
      }
      break;
    case TOS_USB_CLEAR_ENDPOINT:
      if ((request->endpoint & 0x70U) || !(request->endpoint & HOST_ENDPOINT_NUMBER) ||
          device_busy(host, device->id) || !device->mps[endpoint_index(request->endpoint)]) {
        error = ESP_ERR_INVALID_STATE;
        break;
      }
      error = usb_host_endpoint_clear(device->handle, request->endpoint);
      break;
    case TOS_USB_TRANSFER:
      error = launch_transfer(host, job, device);
      if (error == ESP_OK)
        return;
      break;
    default:
      error = ESP_ERR_INVALID_ARG;
      break;
  }
done:
  job->result.error = error;
  job->done = true;
}
static void cancel_transfer(usb_app_host_t *host, usb_app_job_t *job) {
  if (job->cancel_sent)
    return;
  if (!job->submitted) {
    job->done = true;
    job->result.status = TOS_USB_CANCELED;
    job->result.error = ESP_FAIL;
    return;
  }
  usb_app_device_t *device = find_device(host, job->request.device);
  if (!device)
    return;
  if (job->request.transfer_type == TOS_USB_CONTROL) {
    /* IDF reserves EP0: disconnect the session rather than free a live URB. */
    host->fatal = ESP_ERR_TIMEOUT;
    if (usb_host_lib_set_root_port_power(false) == ESP_OK)
      job->cancel_sent = true;
  } else {
    esp_err_t error = usb_host_endpoint_halt(device->handle, job->request.endpoint);
    if (error == ESP_OK && usb_host_endpoint_flush(device->handle, job->request.endpoint) == ESP_OK)
      job->cancel_sent = true;
  }
}
esp_err_t usb_app_host_create(const tos_usb_config_t *config, usb_app_host_t **out_host) {
  if (!config || !out_host)
    return ESP_ERR_INVALID_ARG;
  *out_host = NULL;
  usb_app_host_t *host = heap_caps_calloc(1, sizeof(*host), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!host) {
    ESP_LOGE(TAG, "Cannot allocate host state in PSRAM");
    return ESP_ERR_NO_MEM;
  }
  host->config = *config;
  usb_host_config_t settings = {.intr_flags = ESP_INTR_FLAG_LEVEL1,
                                .enum_filter_cb = select_configuration};
  s_enumerating = host;
  esp_err_t error = usb_host_install(&settings);
  if (error != ESP_OK) {
    s_enumerating = NULL;
    free(host);
    return error;
  }
  host->installed = true;
  *out_host = host;
  usb_host_client_config_t client = {
      .max_num_event_msg = HOST_EVENT_QUEUE,
      .async = {.client_event_callback = device_event, .callback_arg = host}};
  error = usb_host_client_register(&client, &host->client);
  return error;
}
void usb_app_host_step(usb_app_host_t *host) {
  if (!host)
    return;
  uint32_t flags = 0;
  (void)usb_host_lib_handle_events(0, &flags);
  if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
    (void)usb_host_device_free_all();
  if (host->client)
    (void)usb_host_client_handle_events(host->client, 0);
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i) {
    usb_app_job_t *job = &host->jobs[i];
    if (!job->id || job->done)
      continue;
    if (host->stopping || job->cancel) {
      job->cancel = true;
      cancel_transfer(host, job);
      continue;
    }
    if (job->submitted && esp_timer_get_time() >= job->deadline) {
      job->result.error = ESP_ERR_TIMEOUT;
      job->cancel = true;
      cancel_transfer(host, job);
      continue;
    }
    if (!job->submitted)
      execute(host, job);
  }
}
esp_err_t usb_app_host_submit(usb_app_host_t *host,
                              const tos_usb_request_t *request,
                              const void *data,
                              uint32_t size,
                              uint32_t *out_ticket) {
  if (!host || !request || !out_ticket)
    return ESP_ERR_INVALID_ARG;
  *out_ticket = 0;
  if (host->stopping || host->fatal)
    return ESP_ERR_INVALID_STATE;
  if (request->operation >= TOS_USB_OPERATION_COUNT || request->length > TOS_USB_MAX_BYTES ||
      size > TOS_USB_MAX_BYTES || (size && !data) || request->reserved ||
      request->timeout_ms > TOS_USB_TIMEOUT_MAX_MS)
    return ESP_ERR_INVALID_ARG;
  if (request->operation == TOS_USB_TRANSFER) {
    bool input = request->transfer_type == TOS_USB_CONTROL
                     ? (request->setup[0] & HOST_ENDPOINT_IN) != 0
                     : (request->endpoint & HOST_ENDPOINT_IN) != 0;
    if (request->transfer_type >= TOS_USB_TRANSFER_TYPE_COUNT ||
        request->iso_packets > TOS_USB_MAX_ISO_PACKETS ||
        (request->transfer_type != TOS_USB_ISOCHRONOUS && request->iso_packets) ||
        (request->flags && (request->flags != TOS_USB_ZERO_PACKET || input ||
                            request->transfer_type != TOS_USB_BULK)) ||
        (input ? size != 0 : size != request->length))
      return ESP_ERR_INVALID_ARG;
  } else if (size)
    return ESP_ERR_INVALID_ARG;
  usb_app_job_t *job = NULL;
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i)
    if (!host->jobs[i].id) {
      job = &host->jobs[i];
      break;
    }
  if (!job || host->next_job == UINT32_MAX)
    return ESP_ERR_NO_MEM;
  unsigned bytes = request->operation == TOS_USB_CONFIG_DESCRIPTOR   ? HOST_DESCRIPTOR_LIMIT
                   : request->operation == TOS_USB_DEVICE_DESCRIPTOR ? sizeof(usb_device_desc_t)
                                                                     : request->length;
  memset(job, 0, sizeof(*job));
  if (bytes) {
    job->data = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!job->data) {
      ESP_LOGE(TAG, "Cannot allocate USB job buffer: %u", bytes);
      return ESP_ERR_NO_MEM;
    }
  }
  if (size)
    memcpy(job->data, data, size);
  job->request = *request;
  if (!job->request.timeout_ms)
    job->request.timeout_ms = HOST_TIMEOUT_DEFAULT_MS;
  job->id = ++host->next_job;
  *out_ticket = job->id;
  return ESP_OK;
}
esp_err_t usb_app_host_collect(usb_app_host_t *host,
                               uint32_t ticket,
                               tos_usb_result_t *out_result,
                               void *data,
                               uint32_t capacity) {
  if (!host || !out_result)
    return ESP_ERR_INVALID_ARG;
  usb_app_job_t *job = find_job(host, ticket);
  if (!job)
    return ESP_ERR_NOT_FOUND;
  if (!job->done)
    return ESP_ERR_TIMEOUT;
  *out_result = job->result;
  bool input = job->request.operation == TOS_USB_DEVICE_DESCRIPTOR ||
               job->request.operation == TOS_USB_CONFIG_DESCRIPTOR ||
               (job->request.operation == TOS_USB_TRANSFER &&
                (job->request.transfer_type == TOS_USB_CONTROL
                     ? (job->request.setup[0] & HOST_ENDPOINT_IN)
                     : (job->request.endpoint & HOST_ENDPOINT_IN)));
  unsigned bytes = input ? (job->request.transfer_type == TOS_USB_ISOCHRONOUS &&
                                    job->request.operation == TOS_USB_TRANSFER
                                ? job->request.length
                                : job->result.actual_length)
                         : 0;
  if (bytes > capacity || (bytes && !data))
    return ESP_ERR_INVALID_SIZE;
  if (bytes)
    memcpy(data, job->data, bytes);
  if (job->transfer)
    usb_host_transfer_free(job->transfer);
  free(job->data);
  memset(job, 0, sizeof(*job));
  return ESP_OK;
}
esp_err_t usb_app_host_cancel(usb_app_host_t *host, uint32_t ticket) {
  if (!host)
    return ESP_ERR_INVALID_ARG;
  usb_app_job_t *job = find_job(host, ticket);
  if (!job)
    return ESP_ERR_NOT_FOUND;
  job->cancel = true;
  return ESP_OK;
}
void usb_app_host_snapshot(usb_app_host_t *host, tos_usb_snapshot_t *out_snapshot) {
  int count = 0;
  out_snapshot->error = host->fatal;
  out_snapshot->device_count = 0;
  memset(out_snapshot->addresses, 0, sizeof(out_snapshot->addresses));
  if (usb_host_device_addr_list_fill(TOS_USB_MAX_DEVICES, out_snapshot->addresses, &count) ==
      ESP_OK)
    out_snapshot->device_count = count;
}
esp_err_t usb_app_host_destroy(usb_app_host_t *host) {
  if (!host)
    return ESP_OK;
  host->stopping = true;
  usb_app_host_step(host);
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i) {
    usb_app_job_t *job = &host->jobs[i];
    if (job->id && !job->done)
      return ESP_ERR_TIMEOUT;
  }
  for (unsigned i = 0; i < TOS_USB_MAX_JOBS; ++i) {
    if (host->jobs[i].transfer)
      usb_host_transfer_free(host->jobs[i].transfer);
    free(host->jobs[i].data);
    memset(&host->jobs[i], 0, sizeof(host->jobs[i]));
  }
  for (unsigned i = 0; i < TOS_USB_MAX_DEVICES; ++i)
    if (host->devices[i].id) {
      esp_err_t error = close_device(host, &host->devices[i]);
      if (error != ESP_OK)
        return error;
    }
  if (host->client) {
    esp_err_t error = usb_host_client_deregister(host->client);
    if (error != ESP_OK)
      return error;
    host->client = NULL;
  }
  (void)usb_host_device_free_all();
  usb_app_host_step(host);
  esp_err_t error = usb_host_uninstall();
  if (error != ESP_OK)
    return error;
  s_enumerating = NULL;
  free(host);
  return ESP_OK;
}
