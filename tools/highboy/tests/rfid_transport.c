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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host_link.h"
#include "host_link_gatt.h"
#include "host_transport.h"
#include "rfid_file.h"
#include "spi_bridge.h"

#define TINYUSB_CDC_ACM_0 0
#define USB_PACKET_BYTES 64U
#define FULL_PAGE_BYTES (24U + RFID_FILE_PAGE_SIZE * RFID_FILE_NAME_SIZE)
#define LOCATE_PAGE_BYTES (FULL_PAGE_BYTES + sizeof(uint16_t) + RFID_FILE_NAME_SIZE)
#include "rfid_transport_types.h"

typedef int tinyusb_cdcacm_itf_t;
typedef int cdcacm_event_t;
struct os_mbuf {
  const uint8_t *data;
  uint16_t length;
};

static const char *TAG = "RFID_TRANSPORT_TEST";
static bool s_tx_lock, s_device_held, s_stream_enabled;
static SemaphoreHandle_t s_tx_mutex = &s_tx_lock;
static uint8_t s_tx_seq;
static ble_reassembly_t s_rx;
static bool s_is_connected = true, s_cdc_up = true;
static uint16_t s_conn_handle = 7, s_tx_attr_handle = 11, s_mtu;
static host_link_writer_t s_owner;
static uint32_t s_generation;
static uint8_t s_frame[HOST_LINK_MAX_FRAME];
static void (*s_receiver)(const uint8_t *, size_t);
static size_t s_length, s_received, s_read;
static unsigned s_chunks, s_notifications, s_flushes, s_clears;
static bool s_fail_spi, s_stall_usb, s_replace;

static void cdc_write(uint32_t generation, const uint8_t *frame, size_t len);
static void ble_write(uint32_t generation, const uint8_t *frame, size_t len);
static void on_rx_stream(spi_id_t id, const uint8_t *payload, uint8_t len);

static void reset_io(host_link_writer_t writer) {
  assert(!s_device_held && !s_tx_lock);
  s_owner = writer;
  ++s_generation;
  s_received = s_read = s_chunks = s_notifications = s_flushes = s_clears = 0;
  s_fail_spi = s_stall_usb = s_replace = false;
}

static void receive(const uint8_t *data, size_t len) {
  assert(len && s_received + len <= s_length);
  assert(!memcmp(data, s_frame + s_received, len));
  s_received += len;
  if (s_receiver) s_receiver(data, len);
}

uint32_t host_link_session_generation(host_link_writer_t writer) {
  return writer == s_owner ? s_generation : 0;
}
bool host_link_generation_matches(host_link_writer_t writer, uint32_t generation) {
  return generation && generation == host_link_session_generation(writer);
}
void host_link_session_release_generation(host_link_writer_t writer, uint32_t generation) {
  assert(host_link_generation_matches(writer, generation));
  s_owner = NULL;
}
bool host_link_feed(host_link_writer_t writer, uint32_t generation, const uint8_t *data, size_t len) {
  assert(host_link_generation_matches(writer, generation));
  receive(data, len);
  return true;
}

bool spi_bridge_stream_is_enabled(spi_id_t id) {
  assert(id == SPI_ID_HOST_RX);
  return s_stream_enabled;
}
void spi_bridge_stream_enable(spi_id_t id, bool enabled) {
  assert(id == SPI_ID_HOST_RX);
  s_stream_enabled = enabled;
}
bool spi_bridge_stream_push(spi_id_t id, const uint8_t *data, uint8_t len) {
  assert(spi_bridge_stream_is_enabled(id));
  on_rx_stream(id, data, len);
  return true;
}
static esp_err_t spi_bridge_send_command(spi_id_t id, const uint8_t *data, uint8_t len,
                                         void *header, void *out, size_t capacity, int timeout) {
  assert(id == SPI_ID_HOST_TX && !header && !out && !capacity && timeout > 0);
  assert(!s_tx_lock);
  if (++s_chunks == 2 && s_fail_spi) return ESP_FAIL;
  host_transport_inject_tx_chunk(data, len);
  if (s_replace) ++s_generation;
  return ESP_OK;
}

bool host_link_gatt_is_connected(void) { return s_is_connected; }
bool host_link_gatt_is_subscribed(void) { return s_is_connected; }
static uint16_t ble_att_mtu(uint16_t conn) {
  assert(conn == s_conn_handle);
  return s_mtu;
}
static struct os_mbuf *ble_hs_mbuf_from_flat(const uint8_t *data, uint16_t length) {
  static struct os_mbuf packet;
  assert(length <= s_mtu - 3);
  packet = (struct os_mbuf){data, length};
  return &packet;
}
static int ble_gatts_notify_custom(uint16_t conn, uint16_t attr, struct os_mbuf *packet) {
  assert(conn == s_conn_handle && attr == s_tx_attr_handle);
  ++s_notifications;
  receive(packet->data, packet->length);
  return 0;
}

static bool busb_device_acquire(void) {
  assert(!s_device_held);
  s_device_held = true;
  return true;
}
static void busb_device_release(void) { assert(s_device_held);s_device_held = false; }
static bool busb_msc_is_exposed(void) { return false; }
static bool usb_mux_is_native(void) { return true; }
static bool tud_cdc_n_connected(int itf) { assert(itf == HOST_LINK_CDC_ITF);return true; }
static void tud_cdc_n_write_clear(int itf) {
  assert(s_device_held && itf == HOST_LINK_CDC_ITF);
  ++s_clears;
}
static esp_err_t tinyusb_cdcacm_read(int itf, uint8_t *out, size_t cap, size_t *count) {
  assert(itf == HOST_LINK_CDC_ITF && s_read <= s_length);
  *count = s_length - s_read < cap ? s_length - s_read : cap;
  memcpy(out, s_frame + s_read, *count);
  s_read += *count;
  return ESP_OK;
}
static size_t tinyusb_cdcacm_write_queue(int itf, const uint8_t *data, size_t len) {
  assert(s_device_held && itf == HOST_LINK_CDC_ITF);
  if (s_stall_usb || !s_flushes) return 0;
  size_t count = len < USB_PACKET_BYTES ? len : USB_PACKET_BYTES;
  receive(data, count);
  if (s_replace) ++s_generation;
  return count;
}
static void tinyusb_cdcacm_write_flush(int itf, unsigned timeout) {
  assert(s_device_held && itf == HOST_LINK_CDC_ITF && timeout > 0);
  ++s_flushes;
}

#include "rfid_transport_callbacks.h"

static void check_interruption(void) {
  reset_io(ble_write);
  s_fail_spi = true;
  ble_write(s_generation, s_frame, s_length);
  assert(!s_owner && s_chunks == 2 && !s_received);
  host_transport_reset();
  reset_io(ble_write);
  s_replace = true;
  ble_write(s_generation, s_frame, s_length);
  assert(s_chunks == 1 && !s_received);
  host_transport_reset();
  reset_io(cdc_write);
  s_stall_usb = true;
  cdc_write(s_generation, s_frame, s_length);
  assert(!s_owner && s_clears == 1 && s_flushes == HOST_LINK_CDC_MAX_STALLS && !s_received);
  reset_io(cdc_write);
  s_replace = true;
  cdc_write(s_generation, s_frame, s_length);
  assert(s_clears == 1 && s_received == USB_PACKET_BYTES && !s_device_held);
}

static void transfer(uint16_t mtu, bool response) {
  if (mtu) {
    reset_io(ble_write);
    s_mtu = mtu;
    size_t capacity = s_mtu - 3;
    if (response) {
      ble_write(s_generation, s_frame, s_length);
      assert(s_notifications == (s_length + capacity - 1) / capacity);
      assert(s_chunks == (s_length + SPI_MESH_CHUNK_PAYLOAD_MAX - 1) / SPI_MESH_CHUNK_PAYLOAD_MAX);
    } else {
      for (size_t pos = 0; pos < s_length; pos += capacity) {
        size_t count = s_length - pos < capacity ? s_length - pos : capacity;
        assert(host_transport_send_to_p4(s_frame + pos, count));
      }
    }
    assert(s_received == s_length && s_owner == ble_write);
    return;
  }
  reset_io(cdc_write);
  if (response) {
    cdc_write(s_generation, s_frame, s_length);
    assert(s_flushes == 2 && !s_clears);
  } else {
    cdc_rx_cb(HOST_LINK_CDC_ITF, NULL);
  }
  assert(s_received == s_length && s_owner == cdc_write && !s_device_held);
}

void rfid_transport_signed(const uint8_t *frame, size_t length, bool ble, bool response,
                           void (*receiver)(const uint8_t *, size_t)) {
  assert(frame && length && length <= sizeof(s_frame) && receiver && !s_receiver);
  assert(host_transport_init() == ESP_OK);
  s_length = length;
  memcpy(s_frame, frame, length);
  s_receiver = receiver;
  transfer(ble ? 23 : 0, response);
  s_receiver = NULL;
}

void rfid_transport_check(const uint8_t *data, size_t length, bool response) {
  // Exercise every MTU and interrupted writes independently of the authenticated sessions.
  size_t prefix = HOST_LINK_HDR_SIZE + HOST_LINK_BODY_HDR + (response ? 1 : 0);
  s_length = prefix + length + HOST_LINK_MAC_SIZE;
  assert(s_length <= sizeof(s_frame) && host_transport_init() == ESP_OK);
  memset(s_frame, 0xa5, s_length);
  memcpy(s_frame + prefix, data, length);
  if (response && (length == FULL_PAGE_BYTES || length == LOCATE_PAGE_BYTES)) check_interruption();

  const uint16_t mtus[] = {23, 247, HOST_PREFERRED_MTU, 0};
  for (size_t i = 0; i < sizeof(mtus) / sizeof(*mtus); ++i) transfer(mtus[i], response);
}
