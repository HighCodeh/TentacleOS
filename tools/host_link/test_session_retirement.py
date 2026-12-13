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
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link.c").read_text()

def extract(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]

fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
static bool s_started;
static void *s_writer, *s_lock;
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
static bool host_link_operations_are_idle(void) { return operations_idle; }
#define portMAX_DELAY 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define xSemaphoreTakeRecursive(lock, timeout) ((void)(lock), (void)(timeout))
#define xSemaphoreGiveRecursive(lock) ((void)(lock))
static void host_link_sec_reset(void) {}
bool host_link_session_is_retired(void);
static void teardown_session(void) {
  assert(!host_link_session_is_retired() || !operations_idle);
  cleanups++;
  if (race_disconnect) {s_generation++;race_disconnect=false;}
}
"""
test = r"""
int main(void) {
  assert(host_link_session_is_retired());
  s_started=true;
  assert(!host_link_session_is_retired());
  reconcile_session();
  assert(host_link_session_is_retired() && cleanups==1);
  s_writer=(void*)1;s_generation++;
  reconcile_session();
  assert(!host_link_session_is_retired());
  s_writer=NULL;s_generation++;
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
  usb_pending=true;usb_result=ESP_ERR_NOT_FINISHED;
  reconcile_session();assert(usb_stops==0);
  usb_result=9;
  reconcile_session();assert(usb_stops==1);
  assert(ethernet_ticks==8 && apdu_ticks==8 && usb_ticks==8);

}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    code = fixture + extract("bool host_link_session_is_retired(void) {")
    code += extract("static void reconcile_session(void) {") + test
    (path / "test.c").write_text(code)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(path / "test.c"),
                    "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("Companion core retirement barrier tests passed.")
