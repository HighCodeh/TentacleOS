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
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "host_link.h"
#include "host_link_dispatch.h"
#include "host_link_files.h"
#include "host_link_rfid.h"
#include "host_link_sec.h"
#include "rfid_service.h"
#include "spi_protocol.h"
#include "rfid_session_sizes.h"

static const char *TAG = "RFID_SESSION_TEST";
static uint8_t s_acc[HOST_LINK_MAX_FRAME], s_reply[HOST_LINK_MAX_FRAME];
static size_t s_acc_len, s_reply_len;
static uint32_t s_generation = 1, s_worker_generation = 1;
static uint32_t s_dispatch_generation, s_ready_generation, s_tx_counter;
static host_link_writer_t s_writer, s_web_writer;
static pthread_mutex_t s_state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_tx_lock;
static pthread_mutex_t *s_lock = &s_tx_lock;
static bool s_is_emitting;

void pairing_test_boot(void);
uint8_t rfid_session_dispatch(host_rf_request_t *request);
void rfid_session_release_worker(void);
void rfid_transport_signed(const uint8_t *frame, size_t length, bool ble, bool response,
                           void (*receiver)(const uint8_t *, size_t));

static void process_frame(const uint8_t *frame, size_t total);
static void handle_hello(const uint8_t *payload, uint16_t length);
static void emit_frame(uint32_t generation, uint8_t type, uint8_t category, uint8_t op,
                       const uint8_t *payload, uint16_t length);
static void send_resp(uint8_t category, uint8_t op, uint8_t status,
                      const uint8_t *data, uint16_t length);

// Only RFID is installed in this synchronous dispatcher. Unexpected routes fail the test.
static uint8_t unexpected_handler(host_rf_request_t *request) {
  (void)request;
  abort();
}

static void teardown_session(void) {
  host_rfid_disconnect();
  rfid_session_release_worker();
}

#define host_usb_route_is_pending() false
#define host_nfc_p2p_is_active() false
#define host_nfc_catalog_is_active() false
#define host_nfc_dictionary_is_active() false
#define host_nfc_config_is_active() false
#define host_emv_is_active() false
#define host_apdu_is_active() false
#define host_nfc_protocol_is_active() false
#define host_nfc_mutation_is_active() false
#define host_usb_route_handle unexpected_handler
#define host_ble_preset_handle unexpected_handler
#define host_nfc_p2p_handle unexpected_handler
#define host_nfc_catalog_handle unexpected_handler
#define host_nfc_dictionary_handle unexpected_handler
#define host_nfc_config_handle unexpected_handler
#define host_emv_handle unexpected_handler
#define host_apdu_handle unexpected_handler
#define host_nfc_protocol_handle unexpected_handler
#define host_nfc_mutation_handle unexpected_handler
#define host_nfc_store_handle unexpected_handler
#define host_rfid_store_handle unexpected_handler
#define host_rf_handle unexpected_handler
#define host_link_dispatch_invoke(request) ((void)(request), abort(), false)
#define dispatch_cmd(...) abort()
#define host_link_generation_matches(writer, generation) \
  ((writer) == s_writer && (generation) == s_generation)
#define host_link_session_release_generation(...) abort()
#define xSemaphoreTakeRecursive(lock, ticks) assert(!pthread_mutex_lock(lock))
#define xSemaphoreGiveRecursive(lock) assert(!pthread_mutex_unlock(lock))
#define host_rfid_handle rfid_session_dispatch
#include "rfid_session_callbacks.h"
#undef host_rfid_handle

static void capture(uint32_t generation, const uint8_t *frame, size_t length) {
  assert(generation == s_generation && s_is_emitting && !s_reply_len);
  assert(length >= HOST_LINK_HDR_SIZE && length <= sizeof(s_reply));
  memcpy(s_reply, frame, length);
  s_reply_len = length;
}

static void send_fragment(const uint8_t *data, size_t length) {
  assert(fwrite(data, 1, length, stdout) == length);
}

void rfid_session_run(bool ble) {
  pthread_mutexattr_t attr;
  assert(!pthread_mutexattr_init(&attr));
  assert(!pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE));
  assert(!pthread_mutex_init(s_lock, &attr));
  assert(!pthread_mutexattr_destroy(&attr));
  pairing_test_boot();
  s_writer = capture;
  uint8_t size[2], frame[HOST_LINK_MAX_FRAME];
  for (;;) {
    size_t got = fread(size, 1, sizeof(size), stdin);
    if (!got && feof(stdin)) break;
    assert(got == sizeof(size));
    size_t length = size[0] | ((size_t)size[1] << 8);
    assert(length && length <= sizeof(frame) && fread(frame, 1, length, stdin) == length);
    s_dispatch_generation = s_generation;
    s_reply_len = 0;
    rfid_transport_signed(frame, length, ble, false, parse_bytes);
    assert(!s_is_emitting && !s_acc_len);
    size[0] = (uint8_t)s_reply_len;
    size[1] = (uint8_t)(s_reply_len >> 8);
    send_fragment(size, sizeof(size));
    if (s_reply_len) rfid_transport_signed(s_reply, s_reply_len, ble, true, send_fragment);
    assert(!fflush(stdout));
  }
  teardown_session();
  host_link_sec_reset();
  assert(!host_link_sec_is_authenticated() && !pthread_mutex_destroy(s_lock));
}
