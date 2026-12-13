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

"""Execute router AP restoration with injected DHCP/DNS failures."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/ethernet_router/ethernet_router.c").read_text()
stop_dhcp = re.search(r"static esp_err_t stop_ap_dhcp\(.*?\n}", source, re.S).group()
stop_forwarding = re.search(r"static void stop_forwarding\(.*?\n}", source, re.S).group()
function = re.search(r"static esp_err_t restore_ap\(.*?\n}", source, re.S).group()
fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int esp_netif_t;
typedef int esp_netif_dhcp_status_t;
typedef int esp_netif_dns_info_t;
#define ESP_OK 0
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED 2
#define ESP_NETIF_DNS_MAIN 0
#define ESP_NETIF_OP_SET 1
#define ESP_NETIF_DOMAIN_NAME_SERVER 2
#define ESP_NETIF_DHCP_STARTED 1
#define ROUTER_POLL_MS 10
#define pdMS_TO_TICKS(value) (value)
static int napt_failures, napt_calls, delays, failure_calls;
static int esp_netif_napt_disable(esp_netif_t *ap) {
 assert(ap); napt_calls++; return napt_calls <= napt_failures ? 9 : ESP_OK;
}
static void failure(int error) { assert(error==9); failure_calls++; }
static void vTaskDelay(int delay) { assert(delay==ROUTER_POLL_MS); assert(++delays<10); }
static int calls, fail_at, stop_result;
static uint8_t expected_offer=1;
static int step(void) { calls++; return calls == fail_at ? 9 : 0; }
static int esp_netif_dhcps_stop(esp_netif_t *ap) {
 assert(ap); int ret=step(); return ret ? ret : stop_result;
}
static int esp_netif_set_dns_info(esp_netif_t *ap,int kind,esp_netif_dns_info_t *dns) {
 assert(ap && kind==ESP_NETIF_DNS_MAIN && *dns==123); return step();
}
static int esp_netif_dhcps_option(esp_netif_t *ap,int op,int kind,void *value,size_t len) {
 assert(ap && op==ESP_NETIF_OP_SET && kind==ESP_NETIF_DOMAIN_NAME_SERVER);
 assert(len==1 && *(uint8_t *)value==expected_offer); return step();
}
static int esp_netif_dhcps_start(esp_netif_t *ap) { assert(ap); return step(); }
"""
test = r"""
int main(void) {
 esp_netif_t ap=1; esp_netif_dns_info_t dns=123;
 stop_forwarding(&ap);
 assert(napt_calls==1 && !delays && !failure_calls);
 napt_calls=0;napt_failures=3;
 stop_forwarding(&ap);
 assert(napt_calls==4 && delays==3 && failure_calls==1);
 fail_at=1;
 assert(stop_ap_dhcp(&ap)==9 && calls==1);
 calls=0;fail_at=0;
 assert(restore_ap(&ap,&dns,ESP_NETIF_DHCP_STARTED,1)==0 && calls==4);
 calls=0; assert(restore_ap(&ap,&dns,0,1)==0 && calls==3);
 stop_result=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED;
 calls=0; assert(restore_ap(&ap,&dns,ESP_NETIF_DHCP_STARTED,1)==0 && calls==4);
 calls=0;expected_offer=0;
 assert(restore_ap(&ap,&dns,ESP_NETIF_DHCP_STARTED,0)==0 && calls==4);
 expected_offer=1;stop_result=0;
 for(int stage=1;stage<=4;stage++) {
  calls=0;fail_at=stage;
  assert(restore_ap(&ap,&dns,ESP_NETIF_DHCP_STARTED,1)==9 && calls==stage);
  calls=0;fail_at=0;
  assert(restore_ap(&ap,&dns,ESP_NETIF_DHCP_STARTED,1)==0 && calls==4);
 }
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "test.c").write_text(fixture + stop_dhcp + stop_forwarding + function + test)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(root / "test.c"),
                    "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
print("Router AP restoration, failure short-circuit and retry passed")
