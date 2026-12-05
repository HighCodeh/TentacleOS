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
#
"""Exercise real startup retry paths against transient and permanent driver failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/sdr/sdr_service.c").read_text()
functions = source[source.index("static esp_err_t enter_source"):source.index("static void power_error")]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 259
#define ROLE_SETTLE_US 2000000LL
#define ROUTE_WAIT_US 1000000LL
#define POLL_MS 10
#define pdMS_TO_TICKS(x) (x)
static atomic_bool s_stop;
static int64_t now;
static int failures, calls, permanent;
static bool role;
static int64_t esp_timer_get_time(void) { return now; }
static void vTaskDelay(int ms) { now += ms * 1000; }
static bool husb320_host_mode(void) { return role; }
static int driver(void) { calls++; return permanent ? permanent : calls <= failures ? ESP_ERR_INVALID_STATE : ESP_OK; }
static int husb320_set_host_mode(bool enabled) { assert(enabled); return driver(); }
static int usb_mux_set_host(bool enabled) { assert(enabled); return driver(); }
/* FUNCTIONS */
static void reset(void) { now=0; failures=calls=permanent=0; role=false; atomic_store(&s_stop,false); }
int main(void) {
 reset(); failures=3; assert(enter_source()==ESP_OK && calls==4 && now==30000);
 reset(); failures=2; assert(route_host()==ESP_OK && calls==3 && now==20000);
 reset(); permanent=ESP_ERR_INVALID_STATE; assert(enter_source()==259 && now==ROLE_SETTLE_US && calls==200);
 reset(); permanent=ESP_ERR_INVALID_STATE; assert(route_host()==259 && now==ROUTE_WAIT_US && calls==100);
 reset(); permanent=ESP_FAIL; assert(enter_source()==ESP_FAIL && calls==1);
 reset(); permanent=ESP_FAIL; assert(route_host()==ESP_FAIL && calls==1);
 reset(); permanent=ESP_ERR_INVALID_STATE; role=true; assert(enter_source()==259 && calls==1);
 reset(); atomic_store(&s_stop,true); assert(enter_source()==ESP_OK && route_host()==ESP_OK && calls==0);
 puts("PASS: source settle, mux contention, bounded failures, partial-init and cancellation");
}
"""
with tempfile.TemporaryDirectory(prefix="sdr-startup-") as temp:
    path=Path(temp)
    (path/"test.c").write_text(fixture.replace("/* FUNCTIONS */", functions))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined,bounds", str(path/"test.c"), "-o", str(path/"test")], check=True)
    subprocess.run([str(path/"test")], check=True, timeout=10)
