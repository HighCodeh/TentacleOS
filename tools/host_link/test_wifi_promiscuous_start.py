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


"""Compile the native checked promiscuous start with injected driver failures."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / "firmware_c5/components/Service/wifi/wifi_service.c").read_text()
start = source.index("esp_err_t wifi_service_promiscuous_start_checked(")
production = source[start:source.index("\nvoid wifi_service_promiscuous_start(", start)]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
typedef int esp_err_t;
typedef void (*wifi_promiscuous_cb_t)(void);
typedef struct {int filter_mask;} wifi_promiscuous_filter_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static bool s_promiscuous_active;
static int failure,filters,callbacks,enables,clears;
static int esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t *filter){assert(filter);filters++;return failure==1?11:0;}
static int esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb){if(!cb){clears++;return 0;}callbacks++;return failure==2?12:0;}
static int esp_wifi_set_promiscuous(bool on){assert(on);enables++;return failure==3?13:0;}
static void callback(void){}
/* PRODUCTION */
int main(void){
 wifi_promiscuous_filter_t filter={0};
 for(failure=1;failure<=3;failure++){
  filters=callbacks=enables=clears=0;s_promiscuous_active=false;
  assert(wifi_service_promiscuous_start_checked(callback,&filter)==10+failure);
  assert(!s_promiscuous_active && clears==1 && filters==1);
  assert(callbacks==(failure>=2));assert(enables==(failure==3));
 }
 failure=0;filters=callbacks=enables=clears=0;
 assert(wifi_service_promiscuous_start_checked(callback,&filter)==0);
 assert(s_promiscuous_active && filters==1 && callbacks==1 && enables==1 && !clears);
 assert(wifi_service_promiscuous_start_checked(callback,&filter)==ESP_ERR_INVALID_STATE);
 assert(filters==1 && callbacks==1 && enables==1 && !clears);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-promisc-") as temp:
    path = Path(temp)
    (path / "test.c").write_text(fixture.replace("/* PRODUCTION */", production))
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
print("Checked promiscuous start rejects busy ownership and unwinds driver failures")
