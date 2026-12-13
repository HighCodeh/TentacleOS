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

"""Run the production C5 router worker against fault-injected network mocks."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_c5/components/Service/ethernet_router/ethernet_router.c").read_text()
worker = source[source.index("static esp_err_t stop_ap_dhcp("):source.index("spi_status_t ethernet_router_exchange(")]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef int esp_netif_t;
typedef int wifi_mode_t;
typedef int esp_netif_dhcp_status_t;
typedef struct { uint32_t addr; } address_t;
typedef struct { address_t ip,netmask,gw; } esp_netif_ip_info_t;
typedef struct { struct { struct { address_t ip4; } u_addr; } ip; } esp_netif_dns_info_t;
typedef struct { const char *if_key,*if_desc; int route_prio; } esp_netif_inherent_config_t;
typedef struct { void *handle; int (*transmit)(void*,void*,size_t); void (*driver_free_rx_buffer)(void*,void*); } esp_netif_driver_ifconfig_t;
typedef struct { void *base,*driver,*stack; } esp_netif_config_t;
typedef struct { uint16_t length; uint8_t bytes[1600]; } ethernet_router_packet_t;
#define ESP_OK 0
#define ESP_FAIL 10
#define ESP_ERR_INVALID_STATE 11
#define ESP_ERR_NO_MEM 12
#define ESP_ERR_TIMEOUT 13
#define ESP_ERR_INVALID_ARG 14
#define ESP_ERR_INVALID_RESPONSE 15
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED 16
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED 17
#define ESP_NETIF_DNS_MAIN 0
#define ESP_NETIF_DOMAIN_NAME_SERVER 1
#define ESP_NETIF_OP_GET 0
#define ESP_NETIF_OP_SET 1
#define ESP_NETIF_DHCP_STARTED 1
#define ESP_NETIF_DHCP_STOPPED 0
#define WIFI_MODE_NULL 0
#define WIFI_MODE_AP 2
#define ROUTER_POLL_MS 10
#define DHCP_TIMEOUT_US 60000000LL
#define UPLINK_ROUTE_PRIORITY 150
#define DHCP_OFFER_DNS 2
#define MALLOC_CAP_SPIRAM 1
#define SPI_ETHERNET_STATE_SHARING 2
#define pdTRUE 1
#define portMAX_DELAY 0
#define pdMS_TO_TICKS(x) (x)
#define ESP_NETIF_INHERENT_DEFAULT_ETH() ((esp_netif_inherent_config_t){0})
#define ESP_NETIF_NETSTACK_DEFAULT_ETH NULL
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define xSemaphoreTake(...) ((void)0)
#define xSemaphoreGive(...) ((void)0)
static int ap, uplink, previous, *current_default;
static esp_netif_t *s_netif;
static bool s_adopt_companion_ap, borrowed, napt, created, dhcp, wifi_active;
static atomic_bool s_active;
static void *s_rx,*s_tx,*s_storage,*s_rx_packet,*s_tx_packet;
static struct { uint8_t mac[6]; } s_start;
static struct { int state; uint32_t ip, mask, gateway; } s_status;
static int call_count, fail_at, last_error, failures, delay_count, alive_count;
static int wifi_starts,wifi_stops,mode_writes,returns,deleted,queues;
static uint32_t dns_value;
static uint8_t offer_value;
static bool collision,no_address,missing_ap,missing_dns;
static int step(void) { return ++call_count==fail_at ? ESP_FAIL : ESP_OK; }
static bool alive(void) { return alive_count++ == 0; }
static void failure(int error) { assert(error);last_error=error;failures++; }
static void vTaskDelay(int ticks) { assert(ticks==ROUTER_POLL_MS);assert(++delay_count<20); }
static void vTaskDelete(void *task) { assert(!task);deleted++; }
static void vQueueDelete(void *queue) { assert(queue);queues++; }
static int transmit(void *h,void *b,size_t n) { (void)h;(void)b;(void)n;return 0; }
static void free_rx(void *h,void *b) { (void)h;free(b); }
static int xQueueReceive(void *q,void *p,int ticks) { (void)q;(void)p;(void)ticks;return 0; }
static void *heap_caps_malloc(size_t size,int caps) { assert(caps==1);return malloc(size); }
static int esp_netif_receive(void *net,void *p,size_t len,void *arg) { (void)net;(void)len;(void)arg;free(p);return 0; }
static esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) { assert(!strcmp(key,"WIFI_AP_DEF"));return missing_ap ? NULL : &ap; }
static esp_netif_t *esp_netif_get_default_netif(void) { return current_default; }
static int wifi_service_companion_ap_borrow(void) { int e=step();if(!e) {assert(!borrowed);borrowed=true;}return e; }
static int wifi_service_companion_ap_return(void) {
 assert(borrowed && !napt && !created && current_default==&previous);
 assert(dhcp && dns_value==123 && offer_value==1);
 int e=step();if(!e){borrowed=false;returns++;}return e;
}
static int esp_netif_get_ip_info(esp_netif_t *net,esp_netif_ip_info_t *info) {
 int e=step();if(e)return e;
 info->ip.addr=net==&ap || collision ? 0xC0A80401 : no_address ? 0 : 0xC0A80102;
 info->netmask.addr=0xFFFFFF00;info->gw.addr=0xC0A80101;return 0;
}
static int esp_netif_get_dns_info(esp_netif_t *net,int kind,esp_netif_dns_info_t *dns) {
 (void)kind;int e=step();if(!e)dns->ip.u_addr.ip4.addr=net==&ap ? dns_value : missing_dns ? 0 : 456;return e;
}
static int esp_wifi_get_mode(wifi_mode_t *mode) { int e=step();if(!e)*mode=3;return e; }
static int esp_netif_dhcps_get_status(esp_netif_t *net,int *status) { assert(net==&ap);int e=step();if(!e)*status=dhcp;return e; }
static int esp_netif_dhcps_option(esp_netif_t *net,int op,int kind,void *value,size_t size) {
 assert(net==&ap && kind==1 && size==1);int e=step();if(e)return e;
 if(op==ESP_NETIF_OP_GET)*(uint8_t*)value=offer_value;else {assert(!dhcp);offer_value=*(uint8_t*)value;}return 0;
}
static esp_netif_t *esp_netif_new(esp_netif_config_t *config) { assert(config);if(step())return NULL;created=true;return &uplink; }
static int esp_netif_set_mac(esp_netif_t *net,const uint8_t *mac) { assert(net==&uplink && mac);return step(); }
static void action(esp_netif_t *net,void *a,int b,void *c) { assert(net==&uplink);(void)a;(void)b;(void)c; }
#define esp_netif_action_start action
#define esp_netif_action_stop action
#define esp_netif_action_connected action
#define esp_netif_action_disconnected action
static int64_t esp_timer_get_time(void) { static int64_t time;time+=DHCP_TIMEOUT_US+1;return time; }
static int esp_netif_set_default_netif(esp_netif_t *net) { int e=step();if(!e)current_default=net;return e; }
static int esp_netif_dhcps_stop(esp_netif_t *net) { assert(net==&ap);int e=step();if(!e)dhcp=false;return e; }
static int esp_netif_dhcps_start(esp_netif_t *net) { assert(net==&ap);int e=step();if(!e)dhcp=true;return e; }
static int esp_netif_set_dns_info(esp_netif_t *net,int kind,esp_netif_dns_info_t *dns) {
 assert(net==&ap && kind==0);int e=step();if(!e)dns_value=dns->ip.u_addr.ip4.addr;return e;
}
static int esp_wifi_set_mode(int mode) { (void)mode;assert(!borrowed);mode_writes++;return step(); }
static void wifi_service_start(void) { assert(!borrowed);wifi_starts++;wifi_active=true; }
static void wifi_service_stop(void) { assert(!borrowed);wifi_stops++;wifi_active=false; }
static bool wifi_service_is_active(void) { return wifi_active; }
static int esp_netif_napt_enable(esp_netif_t *net) { assert(net==&ap);int e=step();if(!e)napt=true;return e; }
static int esp_netif_napt_disable(esp_netif_t *net) { assert(net==&ap);int e=step();if(!e)napt=false;return e; }
static void esp_netif_destroy(esp_netif_t *net) { assert(net==&uplink && !napt);if(borrowed)assert(current_default==&previous);created=false; }
static void reset(int failure_at,bool adopt) {
 assert(!created && !borrowed && !napt);
 s_adopt_companion_ap=adopt;current_default=&previous;dhcp=true;dns_value=123;offer_value=1;
 call_count=0;fail_at=failure_at;last_error=0;failures=0;delay_count=0;alive_count=0;
 wifi_starts=wifi_stops=mode_writes=returns=deleted=queues=0;
 collision=no_address=missing_ap=missing_dns=false;wifi_active=adopt;
 s_rx=&ap;s_tx=&uplink;s_storage=malloc(16);assert(s_storage);atomic_store(&s_active,true);
}
"""
tests = r"""
static void cleaned(void) {
 assert(!s_netif && !s_rx && !s_tx && !s_storage && !atomic_load(&s_active));
 assert(!borrowed && !napt && !created && deleted==1 && queues==2);
}
int main(void) {
 reset(0,true);worker(NULL);cleaned();
 assert(!last_error && returns==1 && !wifi_starts && !wifi_stops && !mode_writes);
 int successful_steps=call_count;
 for(int i=1;i<=successful_steps;i++) {
  reset(i,true);worker(NULL);cleaned();
  assert(!wifi_starts && !wifi_stops && !mode_writes);
  assert(call_count>=i);
  assert(dhcp && dns_value==123 && offer_value==1 && current_default==&previous);
 }
 reset(0,true);collision=true;worker(NULL);cleaned();assert(last_error==ESP_ERR_INVALID_ARG);
 reset(0,true);no_address=true;worker(NULL);cleaned();assert(last_error==ESP_ERR_TIMEOUT);
 reset(0,true);missing_ap=true;worker(NULL);cleaned();assert(last_error==ESP_ERR_INVALID_STATE);
 reset(0,true);missing_dns=true;worker(NULL);cleaned();assert(last_error==ESP_ERR_INVALID_RESPONSE);
 reset(0,false);worker(NULL);cleaned();assert(wifi_starts==1 && wifi_stops==1 && mode_writes==2 && !returns);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "test.c").write_text(fixture + worker + tests)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(root / "test.c"),
                    "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
print("Router worker: AP adoption, every network failure point, cleanup order and native lifecycle passed")
