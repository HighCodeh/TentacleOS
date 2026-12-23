#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Verify session retirement never reports completion before core cleanup."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service"
source = (SERVICE / "host_link/host_link.c").read_text()
rfid = (SERVICE / "rfid/rfid_service.c").read_text()
adapter = (SERVICE / "host_link/host_link_rfid.c").read_text()
notice = source.split("#include", 1)[0]


def extract(signature, code=source):
    start = code.index(signature)
    return code[start:code.index("\n}", start) + 2] + "\n"


# Single-threaded scheduling. Keep the real ticket, discard and publish path.
service_fixture = r"""
#include <assert.h>
#include "rfid_service.h"
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
static int s_lock;
static rfid_service_snapshot_t s_results[RFID_CLIENT_COUNT], *s_active;
static bool s_is_creating, s_is_cancelled, s_discard_result, s_retry_cleanup;
static rfid_service_request_t s_request;
static uint32_t s_next_ticket;
"""
service_cases = r"""
void begin_job(rfid_client_t owner, uint32_t ticket) {
  assert(!rfid_service_is_active());
  s_request = (rfid_service_request_t){.client=owner, .operation=RFID_OPERATION_FIELD};
  s_next_ticket = ticket;
  s_is_cancelled = s_discard_result = s_retry_cleanup = false;
  s_is_creating = true;
}
void advance_job(rfid_stage_t stage) {
  if (s_is_creating) activate_locked(s_next_ticket);
  assert(s_active);
  rfid_service_snapshot_t next = *s_active;
  next.stage = stage;
  next.active = stage < RFID_STAGE_DONE;
  publish(&next);
}
void check_job(uint32_t ticket, bool cancelled, bool discarded, bool retry) {
  assert(find_locked(ticket) != NULL);
  assert(s_is_cancelled == cancelled && s_discard_result == discarded);
  assert(s_retry_cleanup == retry);
  s_retry_cleanup = false;
}
bool has_job(uint32_t ticket) { return find_locked(ticket) != NULL; }
"""

fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>
#include <string.h>
#include "rfid_service.h"
void begin_job(rfid_client_t owner, uint32_t ticket);
void advance_job(rfid_stage_t stage);
void check_job(uint32_t ticket, bool cancelled, bool discarded, bool retry);
bool has_job(uint32_t ticket);
typedef void (*host_link_writer_t)(uint32_t, const uint8_t *, size_t);
typedef struct { bool is_local_rf; } rx_item_t;
static host_link_writer_t s_writer, s_reserved_writer;
static void ble(uint32_t gen, const uint8_t *data, size_t n) {
  (void)gen; (void)data; (void)n; assert(0);
}
static void usb(uint32_t gen, const uint8_t *data, size_t n) {
  (void)gen; (void)data; (void)n; assert(0);
}
static atomic_bool s_has_tracker_session, s_has_gatt_session;
static uint32_t s_ready_generation, s_ticket;
static bool s_started, s_is_valid, usb_owned;
static rfid_service_selection_t s_selection;
static char s_folder[RFID_FILE_NAME_SIZE], s_after[RFID_FILE_NAME_SIZE], s_query[RFID_FILE_NAME_SIZE];
static void *s_lock;
static int wakeups;
static int *s_rx_queue = &wakeups;
static void xQueueSend(int *queue, const rx_item_t *wake, int wait) {
  assert(queue == &wakeups && !wake->is_local_rf && !wait);
  ++*queue;
}
static uint32_t s_generation = 1, s_retired_generation, s_worker_generation;
static uint32_t s_tx_counter, s_dispatch_generation;
static size_t s_acc_len;
static int s_state_lock, cleanups, apdu_ticks, ethernet_ticks;
static void host_ethernet_tick(void) { ethernet_ticks++; }
static void host_apdu_tick(void) { apdu_ticks++; }
#define ESP_ERR_NOT_FINISHED 2
static bool usb_pending;
static int usb_result, usb_ticks, usb_stops;
static void host_usb_route_tick(void) { usb_ticks++; }
static bool host_usb_route_is_pending(void) { return usb_pending; }
static int host_usb_route_result(void) { return usb_result; }
static void host_usb_route_stop(void) { usb_stops++; }
static bool race_disconnect;
static bool operations_idle = true;
static bool s_is_gatt_stopping;
static void stop_gatt_session(void) {}
static bool host_rf_is_active(void) { return !operations_idle; }
static bool host_usb_route_is_active(void) { return usb_owned; }
bool host_link_operations_are_idle(void);
#define portMAX_DELAY 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define xSemaphoreTakeRecursive(lock, timeout) ((void)(lock), (void)(timeout))
#define xSemaphoreGiveRecursive(lock) ((void)(lock))
static void host_link_sec_reset(void) {}
bool host_link_session_is_retired(void);
static void host_ethernet_stop(void) {
  assert(!host_link_session_is_retired() || !host_link_operations_are_idle());
  cleanups++;
  if (race_disconnect) {s_generation++;race_disconnect=false;}
}
"""
test = r"""
static void check_disconnect(host_link_writer_t writer, host_link_writer_t other,
                             uint32_t ticket, rfid_stage_t stage) {
  assert(host_link_transport_reserve(writer));
  assert(host_link_session_acquire(writer));
  assert(!host_link_transport_reserve(other));
  assert(!host_link_session_acquire(other));
  reconcile_session();
  uint32_t generation = host_link_session_generation(writer);
  assert(generation && !s_is_valid && !host_link_session_is_retired());
  assert(!host_link_transport_unreserve(writer));
  begin_job(RFID_CLIENT_HOST_LINK, ticket);
  advance_job(stage);
  s_ticket = ticket;
  s_is_valid = true;
  memset(s_folder, 'F', sizeof(s_folder) - 1);
  memset(s_after, 'A', sizeof(s_after) - 1);
  memset(s_query, 'Q', sizeof(s_query) - 1);
  s_selection = (rfid_service_selection_t){.reader=RFID_PROTOCOL_AUTO, .folder=s_folder,
                                           .after=s_after, .query=s_query,
                                           .favorite={RFID_FAVORITE_UP, 1}};
  host_link_session_release_generation(writer, generation - 1);
  reconcile_session();
  assert(host_link_session_generation(writer) == generation && s_is_valid);
  assert(s_selection.folder == s_folder && s_selection.after == s_after);
  assert(strlen(s_folder) == sizeof(s_folder) - 1 && strlen(s_after) == sizeof(s_after) - 1);
  check_job(ticket, false, false, false);
  host_link_session_release_generation(writer, generation);
  assert(!host_link_session_is_retired() && !host_link_transport_unreserve(writer));
  reconcile_session();
  assert(host_link_session_is_retired() && !s_is_valid);
  assert(!s_selection.folder && !s_selection.after && !s_selection.query);
  assert(!s_selection.favorite.action && !s_selection.favorite.page);
  for (size_t i = 0; i < RFID_FILE_NAME_SIZE; i++) assert(!s_folder[i] && !s_after[i] && !s_query[i]);
  assert(!host_link_transport_reserve(other));
  if (stage != RFID_STAGE_DONE) {
    check_job(ticket, stage != RFID_STAGE_STOPPING, true, true);
    advance_job(RFID_STAGE_STOPPING);
    for (unsigned i = 0; i < 3; ++i) {
      reconcile_session();
      assert(!host_link_peripherals_are_idle() && !host_link_operations_are_idle());
      assert(!host_link_transport_unreserve(writer) && !host_link_session_acquire(other));
      check_job(ticket, stage != RFID_STAGE_STOPPING, true, false);
    }
    advance_job(RFID_STAGE_CANCELLED);
  }
  assert(!has_job(ticket) && host_link_operations_are_idle());
  assert(!host_link_transport_unreserve(other));
  assert(host_link_transport_unreserve(writer));
  assert(!host_link_transport_unreserve(writer));
}
static void check_local_job(void) {
  assert(host_link_transport_reserve(ble) && host_link_session_acquire(ble));
  reconcile_session();
  begin_job(RFID_CLIENT_CONSOLE, 80);
  assert(!host_link_peripherals_are_idle());
  host_link_session_release(ble);
  reconcile_session();
  assert(host_link_session_is_retired() && !host_link_transport_unreserve(ble));
  advance_job(RFID_STAGE_READING);
  reconcile_session();
  assert(!host_link_transport_unreserve(ble));
  check_job(80, false, false, false);
  advance_job(RFID_STAGE_DONE);
  usb_owned = true;
  assert(host_link_peripherals_are_idle() && !host_link_operations_are_idle());
  assert(!host_link_transport_unreserve(ble));
  usb_owned = false;
  assert(host_link_transport_unreserve(ble));
  assert(host_link_session_acquire(usb));
  reconcile_session();
  host_link_session_release(usb);
  reconcile_session();
  assert(has_job(80) && !s_is_valid);
}
int main(void) {
  assert(host_link_session_is_retired());
  s_started=true;
  assert(!host_link_session_is_retired());
  reconcile_session();
  assert(host_link_session_is_retired() && cleanups==1);
  assert(host_link_session_acquire(ble));
  reconcile_session();
  assert(!host_link_session_is_retired());
  host_link_session_release(ble);
  assert(!host_link_session_is_retired());
  race_disconnect=true;
  reconcile_session();
  assert(host_link_session_is_retired() && cleanups==4);
  reconcile_session();
  assert(cleanups==4);
  operations_idle=false;
  reconcile_session();
  assert(cleanups==5);
  operations_idle=true;
  reconcile_session();
  assert(cleanups==5);
  assert(apdu_ticks==6 && usb_ticks==6 && ethernet_ticks==6);
  assert(usb_stops==cleanups);
  usb_pending=true;usb_result=ESP_ERR_NOT_FINISHED;
  reconcile_session();assert(usb_stops==cleanups);
  usb_result=9;
  reconcile_session();assert(usb_stops==cleanups+1);
  assert(ethernet_ticks==8 && apdu_ticks==8 && usb_ticks==8);
  usb_pending=false;
  assert(!host_link_transport_reserve(NULL));
  assert(wakeups == 2);
  check_disconnect(ble, usb, 71, RFID_STAGE_READING);
  check_disconnect(usb, ble, 72, RFID_STAGE_STOPPING);
  check_disconnect(ble, usb, 73, RFID_STAGE_DONE);
  check_local_job();
  assert(wakeups == 12);
}
"""

idle = extract("bool host_link_peripherals_are_idle(void) {")
teardown = extract("static void teardown_session(void) {")
# Unrelated peripherals always report idle and stop synchronously.
idle_stubs = set(re.findall(r"\b(\w+)\(\)", idle)) - {"rfid_service_is_active", "host_rf_is_active"}
stop_stubs = set(re.findall(r"\b(\w+)\(\);", teardown)) - {
    "host_ethernet_stop", "host_usb_route_stop", "stop_gatt_session", "host_rfid_disconnect",
}
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "esp_err.h").write_text(notice + """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_NOT_FOUND 3
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_RESPONSE 0x108
""")
    lifecycle = "".join(extract(signature, rfid) for signature in (
        "bool rfid_service_is_active(void) {",
        "static void activate_locked(uint32_t ticket) {",
        "static rfid_service_snapshot_t *find_locked(uint32_t ticket) {",
        "static esp_err_t stop_ticket(uint32_t ticket, bool discard) {",
        "esp_err_t rfid_service_detach(uint32_t ticket) {",
        "static void update_locked(rfid_service_snapshot_t *value) {",
        "static void publish(rfid_service_snapshot_t *value) {",
    ))
    (path / "service.c").write_text(notice + service_fixture + lifecycle + service_cases)
    code = notice + fixture
    code += "".join(f"static bool {name}(void) {{return false;}}\n" for name in sorted(idle_stubs))
    code += "".join(f"static void {name}(void) {{}}\n" for name in sorted(stop_stubs))
    code += idle + extract("bool host_link_operations_are_idle(void) {")
    code += "".join(extract(signature) for signature in (
        "bool host_link_session_is_retired(void) {",
        "bool host_link_transport_reserve(host_link_writer_t writer) {",
        "bool host_link_transport_unreserve(host_link_writer_t writer) {",
        "bool host_link_session_acquire(host_link_writer_t writer) {",
        "uint32_t host_link_session_generation(host_link_writer_t writer) {",
        "static void release_generation(host_link_writer_t writer, uint32_t generation) {",
        "void host_link_session_release(host_link_writer_t writer) {",
        "void host_link_session_release_generation(host_link_writer_t writer, uint32_t generation) {",
    ))
    code += extract("static void clear_selection(void) {", adapter)
    code += extract("void host_rfid_disconnect(void) {", adapter)
    code += teardown + extract("static void reconcile_session(void) {") + test
    (path / "test.c").write_text(code)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", str(path), "-I", str(SERVICE / "rfid/include"),
                    "-I", str(SERVICE.parent / "Drivers/lf_rfid/include"),
                    str(path / "test.c"), str(path / "service.c"), "-o", str(path / "test")],
                   check=True, timeout=60)
    subprocess.run([str(path / "test")], check=True, timeout=20)
print("Companion retirement, LF ticket cleanup, transport release and reentry passed.")
