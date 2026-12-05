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

"""Fault-inject production C5 worker start/stop paths (host mocks, no radio)."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/nfc_api"))
from test_emu_tx import extract

PREAMBLE = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdatomic.h>
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
typedef int StaticSemaphore_t;
typedef int BaseType_t;
typedef int esp_err_t;
#define pdPASS 1
#define pdTRUE 1
#define ESP_OK 0
#define ESP_ERR_NO_MEM 2
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define SYS_CORE_MAIN 0
#define SYS_PRIO_SERVICE_HI 5
#define pdMS_TO_TICKS(x) (x)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static bool mutex_fail, alloc_fail, task_fail, completed;
static unsigned creates, deletes, allocations;
static void *xSemaphoreCreateMutex(void) {return mutex_fail ? NULL : (void *)1;}
static void *xSemaphoreCreateBinaryStatic(void *storage) {return storage;}
static int xSemaphoreTake(void *sem, unsigned timeout) {
 assert(sem); if (!timeout) {completed=false; return 0;}
 if (completed) {completed=false; return 1;} return 0;
}
static void vSemaphoreDelete(void *sem) {assert(sem);}
static void *heap_caps_calloc(size_t n, size_t size, unsigned caps) {
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)); ++allocations;
 return alloc_fail ? NULL : calloc(n,size);
}
static int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *),const char *name,
 unsigned stack,void *arg,int priority,TaskHandle_t *out,int core,unsigned caps) {
 assert(fn && name && stack && !arg && core==0 && caps==3);++creates;
 if(task_fail)return 0; *out=(void *)2; return 1;
}
static void vTaskDeleteWithCaps(void *task) {assert(task);++deletes;}
"""

def run(code, name):
    with tempfile.TemporaryDirectory(prefix="highboy-dynamic-") as tmp:
        src=Path(tmp)/"test.c"
        src.write_text(PREAMBLE+code)
        exe=Path(tmp)/"test"
        subprocess.run([os.environ.get("CC","cc"),"-std=gnu11","-Wall","-Werror",
                        "-Wno-unused-function","-Wno-unused-variable",
                        "-fsanitize=address,undefined",str(src),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True,timeout=10)
        print(name+": passed")

for module, plural in (("tracker","trackers"),("skimmer","skimmers")):
    s=(ROOT/f"firmware_c5/components/Applications/bluetooth/{module}_detector.c").read_text()
    upper=module.upper()
    code=f"""
#define {upper}_TASK_STACK_SIZE 4096
#define {upper}_TASK_PRIORITY 5
#define {upper}_STOP_TIMEOUT_MS 3000
#define {upper}_DETECTOR_MAX_RESULTS 16
static atomic_bool s_is_running;
static TaskHandle_t s_{module}_task_handle;
static SemaphoreHandle_t s_list_mutex, s_exit_sem;
static StaticSemaphore_t s_exit_storage;
static int *s_found_{plural};
static void monitor_task(void *arg) {{}}
void {module}_detector_stop(void);
"""
    code+=extract(s,f"bool {module}_detector_start(void) {{")
    code+=extract(s,f"void {module}_detector_stop(void) {{")
    code+=f"""
int main(void) {{
 mutex_fail=true; assert(!{module}_detector_start()); assert(!s_is_running && !creates);
 mutex_fail=false; alloc_fail=true; assert(!{module}_detector_start()); assert(!s_is_running && !creates);
 alloc_fail=false; task_fail=true; assert(!{module}_detector_start()); assert(!s_is_running);
 task_fail=false; assert({module}_detector_start()); assert(s_is_running);
 unsigned n=creates; assert(!{module}_detector_start() && creates==n);
 {module}_detector_stop(); assert(s_{module}_task_handle && !s_is_running && !deletes);
 assert(!{module}_detector_start() && creates==n);
 completed=true; {module}_detector_stop(); assert(!s_{module}_task_handle && deletes==1);
 {module}_detector_stop(); assert(deletes==1);
 assert({module}_detector_start()); completed=true; {module}_detector_stop();
 assert(deletes==2);free(s_found_{plural});
}}
"""
    run(code,module)

s=(ROOT/"firmware_c5/components/Service/dns_server/dns_server.c").read_text()
code=r"""
#define DNS_TASK_STACK_SIZE 4096
#define DNS_TASK_PRIORITY 5
#define DNS_STOP_TIMEOUT_MS 3000
static TaskHandle_t s_task_handle;
static atomic_bool s_is_running;
static StaticSemaphore_t s_exit_storage;
static SemaphoreHandle_t s_exit_sem;
static void dns_server_task(void *arg) {}
void stop_dns_server(void);
"""+extract(s,"void start_dns_server(void) {")+extract(s,"void stop_dns_server(void) {")+r"""
int main(void) {
 task_fail=true;start_dns_server();assert(!s_task_handle && !s_is_running);
 task_fail=false;start_dns_server();assert(s_task_handle && s_is_running);
 unsigned n=creates;start_dns_server();assert(n==creates);
 stop_dns_server();assert(s_task_handle && !deletes);
 start_dns_server();assert(n==creates);
 completed=true;stop_dns_server();assert(!s_task_handle && deletes==1);
 stop_dns_server();assert(deletes==1);
 start_dns_server();completed=true;stop_dns_server();assert(deletes==2);
}
"""
run(code,"dns lifecycle")

s=(ROOT/"firmware_c5/components/Service/spi_bridge/session_manager.c").read_text()
code=r"""
#define WATCHDOG_STACK_SIZE 3072
#define SESSION_TIMEOUT_MS 5000
#define SPI_SESSION_WINDOW 64
static SemaphoreHandle_t s_mutex;
static void watchdog_task(void *arg) {}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,
 void *arg,int priority,void *out,int core) {++creates;return !task_fail;}
"""+extract(s,"esp_err_t session_manager_init(void) {")+r"""
int main(void) {
 mutex_fail=true;assert(session_manager_init()==ESP_ERR_NO_MEM && !creates);
 mutex_fail=false;task_fail=true;assert(session_manager_init()==ESP_ERR_NO_MEM && !s_mutex);
 task_fail=false;assert(session_manager_init()==ESP_OK && s_mutex);
 unsigned n=creates;assert(session_manager_init()==ESP_OK && n==creates);
}
"""
run(code,"session initialization")

s=(ROOT/"firmware_c5/components/Service/meshtastic/meshtastic_tcp.c").read_text()
code=r"""
#define TCP_TASK_STACK 4096
#define TCP_TASK_PRIO 5
#define TCP_STOP_TIMEOUT_MS 3000
#define TCP_PORT 4403
#define ESP_ERR_INVALID_STATE 3
static TaskHandle_t s_task_handle;
static atomic_bool s_is_running;
static StaticSemaphore_t s_exit_storage;
static SemaphoreHandle_t s_exit_sem, s_send_mutex;
static unsigned s_node_num, s_rx_state, s_rx_assembly_len, s_rx_expected_len;
static unsigned listener_opens, listener_closes, mdns_removes;
static int listener_result;
static int meshtastic_transport_init(void) {return ESP_OK;}
static void *xSemaphoreCreateRecursiveMutex(void) {return xSemaphoreCreateMutex();}
static int open_listener(void) {++listener_opens;return listener_result;}
static void close_listener(void) {++listener_closes;}
static int register_mdns(void) {return ESP_OK;}
static void mdns_service_remove(const char *a,const char *b) {++mdns_removes;}
static void tcp_task(void *arg) {}
"""+extract(s,"esp_err_t meshtastic_tcp_init(uint32_t node_num) {")+extract(s,"void meshtastic_tcp_stop(void) {")+r"""
int main(void) {
 mutex_fail=true;assert(meshtastic_tcp_init(1)==ESP_ERR_NO_MEM && !listener_opens);
 mutex_fail=false;listener_result=4;assert(meshtastic_tcp_init(1)==4 && !creates);
 listener_result=0;task_fail=true;assert(meshtastic_tcp_init(1)==ESP_ERR_NO_MEM);
 assert(listener_closes==1 && mdns_removes==1 && !s_is_running);
 task_fail=false;assert(meshtastic_tcp_init(1)==ESP_OK);
 unsigned n=creates;meshtastic_tcp_stop();assert(s_task_handle && !deletes);
 assert(meshtastic_tcp_init(1)==ESP_ERR_INVALID_STATE && creates==n);
 completed=true;meshtastic_tcp_stop();assert(!s_task_handle && deletes==1 && mdns_removes==2);
 meshtastic_tcp_stop();assert(deletes==1);
 assert(meshtastic_tcp_init(1)==ESP_OK);completed=true;meshtastic_tcp_stop();
 assert(deletes==2);
}
"""
run(code,"meshtastic TCP lifecycle")

s=(ROOT/"firmware_c5/components/Service/dns_server/dns_server.c").read_text()
code=r"""
#include <setjmp.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#define DNS_BUF_SIZE 512
#define DNS_PORT 53
#define DNS_RECV_TIMEOUT_S 1
typedef struct {uint16_t id,flags,qdcount;} dns_server_header_t;
static atomic_bool s_is_running;
static SemaphoreHandle_t s_exit_sem=(void *)1;
static int fail_stage, closes;
static jmp_buf finished;
static int fake_socket(int a,int b,int c) {return fail_stage==1 ? -1 : 7;}
static int fake_setsockopt(int a,int b,int c,const void *d,socklen_t e) {return fail_stage==2 ? -1 : 0;}
static int fake_bind(int a,const struct sockaddr *b,socklen_t c) {return fail_stage==3 ? -1 : 0;}
static int fake_recvfrom(int a,void *b,size_t c,int d,struct sockaddr *e,socklen_t *f) {
 s_is_running=false;return -1;
}
static void send_dns_response(int a,struct sockaddr_in *b,socklen_t c,uint8_t *d,int e) {}
static int fake_close(int fd) {assert(fd==7);++closes;return 0;}
static void xSemaphoreGive(void *sem) {assert(sem);completed=true;}
static void vTaskSuspend(void *task) {assert(!task);longjmp(finished,1);}
#define socket fake_socket
#define setsockopt fake_setsockopt
#define bind fake_bind
#define recvfrom fake_recvfrom
#define close fake_close
"""+extract(s,"static void dns_server_task(void *pvParameters) {")+r"""
int main(void) {
 for(fail_stage=0;fail_stage<4;++fail_stage) {
  s_is_running=true;completed=false;closes=0;
  if(!setjmp(finished))dns_server_task(NULL);
  assert(completed && !s_is_running && closes==(fail_stage==1 ? 0 : 1));
 }
}
"""
run(code,"DNS worker socket cleanup")

s=(ROOT/"firmware_c5/components/Service/meshtastic/meshtastic_tcp.c").read_text()
code=r"""
#include <setjmp.h>
#define TCP_TASK_TICK_MS 50
#define portMAX_DELAY 0xffffffff
static atomic_bool s_is_running;
static int s_client_fd, closes, depth;
static SemaphoreHandle_t s_send_mutex=(void *)1, s_exit_sem=(void *)2;
static jmp_buf finished;
static int xSemaphoreTakeRecursive(void *m,unsigned t) {assert(!depth);++depth;return 1;}
static void xSemaphoreGiveRecursive(void *m) {assert(depth==1);--depth;}
static void accept_client(void) {assert(depth);s_is_running=false;}
static void drain_recv(void) {assert(depth);s_is_running=false;}
static void close_client(void) {assert(depth);++closes;}
static void close_listener(void) {assert(depth);++closes;}
static void vTaskDelay(unsigned ticks) {}
static void xSemaphoreGive(void *sem) {assert(!depth && closes==2);completed=true;}
static void vTaskSuspend(void *task) {assert(!task);longjmp(finished,1);}
"""+extract(s,"static void tcp_task(void *pvParameters) {")+r"""
int main(void) {
 for(s_client_fd=-1;s_client_fd<1;++s_client_fd) {
  completed=false;s_is_running=true;closes=0;
  if(!setjmp(finished))tcp_task(NULL);
  assert(completed && closes==2 && !depth);
 }
}
"""
run(code,"Meshtastic TCP worker socket ownership")

s=(ROOT/"firmware_c5/components/Applications/bluetooth/ble_scanner.c").read_text()
code=r"""
#define SCANNER_STACK_SIZE 4096
#define SCANNER_TASK_PRIORITY 5
static atomic_bool s_is_scanning;
static TaskHandle_t s_scanner_task_handle;
static void *s_scan_results;
static unsigned s_scan_count;
static void scanner_task(void *arg) {}
static int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,
 void *arg,int priority,TaskHandle_t *out,int core) {
 ++creates;if(task_fail)return 0;*out=(void *)2;return 1;
}
"""+extract(s,"bool ble_scanner_start(void) {")+extract(s,"void ble_scanner_free_results(void) {")+r"""
int main(void) {
 task_fail=true;assert(!ble_scanner_start() && !s_is_scanning);
 task_fail=false;assert(ble_scanner_start());assert(!ble_scanner_start());
 s_scan_results=malloc(32);s_scan_count=1;
 ble_scanner_free_results();assert(s_scan_results && s_scan_count==1);
 s_is_scanning=false;ble_scanner_free_results();assert(!s_scan_results && !s_scan_count);
 ble_scanner_free_results();
}
"""
run(code,"scanner failure and active result ownership")

s=(ROOT/"firmware_c5/components/Service/wifi/wifi_service.c").read_text()
code=r"""
#define HOPPER_STACK_SIZE 4096
#define portMAX_DELAY 0xffffffff
static TaskHandle_t s_hopper_task_handle;
static SemaphoreHandle_t s_hopper_action_mutex;
static StaticSemaphore_t s_hopper_action_storage;
static void channel_hopper_task(void *arg) {}
static void *xSemaphoreCreateMutexStatic(void *p) {return p;}
static void wifi_service_set_capture_hopping(bool active) {assert(!active);}
static void xSemaphoreGive(void *p) {assert(p);}
"""+extract(s,"void wifi_service_start_channel_hopping(void) {")+extract(s,"void wifi_service_stop_channel_hopping(void) {")+r"""
int main(void) {
 task_fail=true;wifi_service_start_channel_hopping();assert(!s_hopper_task_handle);
 assert(creates==1);task_fail=false;wifi_service_start_channel_hopping();
 assert(s_hopper_task_handle && creates==2);
 wifi_service_start_channel_hopping();assert(creates==2);
 completed=true;wifi_service_stop_channel_hopping();assert(!s_hopper_task_handle && deletes==1);
 completed=true;wifi_service_stop_channel_hopping();assert(deletes==1);
}
"""
run(code,"hopper allocation failure without internal fallback")

s=(ROOT/"firmware_c5/components/Service/esp_now/service_esp_now.c").read_text()
code=r"""
#include <string.h>
#define MAX_SESSION_PEERS 4
#define ESP_NOW_NICK_MAX_LEN 16
typedef struct {uint8_t mac[6];char nick[16];int8_t rssi;unsigned last_seen;} session_peer_t;
static session_peer_t *s_session_peers;
static int s_session_peer_count;
static void *heap_caps_malloc(size_t size,unsigned caps) {return heap_caps_calloc(1,size,caps);}
static unsigned esp_log_timestamp(void) {return 1;}
"""+extract(s,"static void update_session_peer(const uint8_t *mac, const char *nick, int8_t rssi) {")+r"""
int main(void) {
 uint8_t mac[6]={1,2,3,4,5,6};alloc_fail=true;
 update_session_peer(mac,"test",-42);assert(!s_session_peers && !s_session_peer_count);
 alloc_fail=false;update_session_peer(mac,"test",-42);
 assert(s_session_peers && s_session_peer_count==1);
 unsigned n=allocations;update_session_peer(mac,"changed",-33);
 assert(allocations==n && s_session_peer_count==1 && s_session_peers[0].rssi==-33);
 free(s_session_peers);
}
"""
run(code,"ESP-NOW peer allocation failure/retry")
