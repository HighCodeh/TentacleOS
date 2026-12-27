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

"""Run the Companion session supervisor with injected cleanup failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / 'firmware_p4/components/Service/host_link/companion_session.c').read_text()
notice = source.split('#include', 1)[0]
source = source[source.index('static const char *TAG'):]
fixture = r"""
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define SPI_ID_HOST_SESSION_RESTART 0x86
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NO_MEM 3
#define ESP_ERR_TIMEOUT 4
#define ESP_LOGE(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGW(...) ((void)TAG)
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
typedef enum {COMPANION_TRANSPORT_BLE,COMPANION_TRANSPORT_WEB,COMPANION_TRANSPORT_COUNT} companion_transport_t;
typedef enum {COMPANION_SESSION_IDLE,COMPANION_SESSION_STARTING,COMPANION_SESSION_WAITING,COMPANION_SESSION_CONNECTED,COMPANION_SESSION_STOPPING,COMPANION_SESSION_ERROR,COMPANION_SESSION_COUNT} companion_session_state_t;
typedef struct {companion_transport_t transport;companion_session_state_t state;bool is_exclusive;esp_err_t error;char address[16];} companion_session_snapshot_t;
typedef struct {bool is_worker_active;int state;esp_err_t error;char address[16];} host_link_web_snapshot_t;
#define HOST_LINK_WEB_CONNECTED 2
#define HOST_LINK_WEB_STARTING 1
#define HOST_LINK_WEB_STOPPING 3
uint8_t companion_session_restart_handle(uint16_t,const uint8_t*,uint16_t,uint8_t*,uint16_t,uint16_t*);
void companion_session_stop(void);
bool companion_session_is_exclusive(void);
void companion_session_get(companion_session_snapshot_t *);
static jmp_buf restart_jump;
typedef enum {COMPANION_C5_ACTION_NONE,COMPANION_C5_ACTION_SYNC,COMPANION_C5_ACTION_REBOOT,COMPANION_C5_ACTION_DOWNLOAD,COMPANION_C5_ACTION_CONSOLE,COMPANION_C5_ACTION_UPDATE,COMPANION_C5_ACTION_COUNT} companion_c5_action_t;
static unsigned restart_mode,arm_override;
static bool connected=true;
static int64_t now;
static int64_t esp_timer_get_time(void){return now;}
static bool fail_task,fail_power,fail_web_start,has_power,web_active;
static unsigned release_calls,release_failures,ble_failures,web_polls,delays,deleted;
static unsigned unreserve_calls, pending_polls;
static bool has_reservation;
static void (*task_fn)(void *);
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,unsigned stack,void *arg,int priority,void *handle,int core){(void)name;(void)stack;(void)arg;(void)handle;assert(priority==SYS_PRIO_SERVICE_LO&&core==SYS_CORE_RADIO);if(fail_task)return 0;task_fn=fn;return pdPASS;}
static void vTaskDelay(unsigned ticks){assert(ticks==200);assert(companion_session_is_exclusive());assert(++delays<20);if(restart_mode&&delays==1){uint16_t size;const uint8_t arm=arm_override?arm_override:restart_mode>=9?3:restart_mode>=5?2:1;assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,&arm,1,NULL,0,&size)==SPI_STATUS_OK);connected=false;if(restart_mode==2||restart_mode==7||restart_mode==11)now=30000001;if(restart_mode==3||restart_mode==6||restart_mode==10)companion_session_stop();if(restart_mode==4||restart_mode==8||restart_mode==12){const uint8_t cancel=0;assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,&cancel,1,NULL,0,&size)==SPI_STATUS_OK);}return;}if(restart_mode!=1&&restart_mode!=5&&restart_mode!=9)companion_session_stop();}
static void esp_restart(void){assert(!has_power&&!web_active&&companion_session_is_exclusive());longjmp(restart_jump,1);}
static void vTaskDelete(void *task){(void)task;assert(!has_power&&!web_active&&!companion_session_is_exclusive());deleted++;}
static esp_err_t power_manager_no_sleep_acquire(void){if(fail_power)return ESP_ERR_TIMEOUT;assert(!has_power);has_power=true;return ESP_OK;}
static esp_err_t power_manager_no_sleep_release(void){assert(has_power&&!has_reservation&&companion_session_is_exclusive());release_calls++;if(release_failures){release_failures--;return ESP_ERR_TIMEOUT;}has_power=false;return ESP_OK;}
static esp_err_t host_link_ble_init(void){return ESP_OK;}
static bool host_link_ble_is_active(void){return false;}
static bool host_link_ble_reserve(void){
  assert(!has_reservation);
  has_reservation=true;
  return true;
}
static esp_err_t host_link_ble_start(void){return ESP_OK;}
static bool host_link_ble_is_connected(void){return connected;}
static bool host_link_is_ble_transport(void){return true;}
static bool host_link_sec_is_authenticated(void){return true;}
static esp_err_t host_link_ble_stop(void){assert(has_power);if(ble_failures){ble_failures--;return ESP_ERR_TIMEOUT;}return ESP_OK;}
static bool host_link_ble_unreserve(void){
  companion_session_snapshot_t state;
  companion_session_get(&state);
  assert(has_reservation && has_power && state.is_exclusive && !release_calls);
  assert(state.state==COMPANION_SESSION_STOPPING && !ble_failures);
  ++unreserve_calls;
  if (pending_polls) {
    --pending_polls;
    return false;
  }
  has_reservation=false;
  return true;
}
static esp_err_t host_link_web_start(void){if(fail_web_start)return ESP_ERR_TIMEOUT;web_active=true;return ESP_OK;}
static void host_link_web_get_snapshot(host_link_web_snapshot_t *s){*s=(host_link_web_snapshot_t){.is_worker_active=true,.state=connected?HOST_LINK_WEB_CONNECTED:0};strcpy(s->address,"192.168.4.1");}
static void host_link_web_stop(void){web_polls=2;}
static bool host_link_web_is_active(void){assert(has_power);if(web_polls){web_polls--;return true;}web_active=false;return false;}
"""
cases = r"""
static void reset(void){assert(!has_power&&!web_active&&!has_reservation);unreserve_calls=pending_polls=0;fail_task=fail_power=fail_web_start=false;release_calls=release_failures=ble_failures=web_polls=delays=deleted=0;task_fn=NULL;restart_mode=arm_override=0;connected=true;now=0;}
int main(void){
 for(unsigned transport=0;transport<COMPANION_TRANSPORT_COUNT;transport++){
  reset();release_failures=2;ble_failures=2;
  assert(companion_session_start(transport)==ESP_OK);
  assert(companion_session_start(transport)==ESP_ERR_INVALID_STATE);
  assert(companion_session_is_exclusive());task_fn(NULL);
  companion_session_snapshot_t snapshot;companion_session_get(&snapshot);
  assert(release_calls==3&&deleted==1&&!snapshot.is_exclusive&&snapshot.state==COMPANION_SESSION_IDLE&&snapshot.error==ESP_OK);
 }
 // The core keeps its reservation while a detached peripheral completes cleanup.
 reset();pending_polls=3;ble_failures=1;release_failures=1;
 assert(companion_session_start(COMPANION_TRANSPORT_BLE)==ESP_OK);
 task_fn(NULL);
 assert(unreserve_calls==4 && !pending_polls && release_calls==2 && deleted==1);
 assert(!has_power && !has_reservation && !companion_session_is_exclusive());
 reset();assert(companion_session_start(COMPANION_TRANSPORT_BLE)==ESP_OK);
 task_fn(NULL);
 assert(unreserve_calls==1 && release_calls==1 && deleted==1);
 reset();fail_task=true;assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_ERR_NO_MEM);assert(!companion_session_is_exclusive());
 reset();fail_power=true;assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);task_fn(NULL);assert(!release_calls&&deleted==1);
 reset();fail_web_start=true;release_failures=1;assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);task_fn(NULL);assert(release_calls==2&&deleted==1);
 companion_session_snapshot_t snapshot;companion_session_get(&snapshot);assert(snapshot.state==COMPANION_SESSION_ERROR&&snapshot.error==ESP_ERR_TIMEOUT);
 for(unsigned mode=2;mode<=4;mode++){
 reset();restart_mode=mode;assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);task_fn(NULL);assert(deleted==1);
 }
 reset();{uint16_t size=99;const uint8_t arm=1,bad=9;
 assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,&arm,1,NULL,0,&size)==SPI_STATUS_BUSY);
 assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,&bad,1,NULL,0,&size)==SPI_STATUS_INVALID_ARG);
 assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,NULL,1,NULL,0,&size)==SPI_STATUS_INVALID_ARG);
 assert(companion_session_restart_handle(SPI_ID_HOST_SESSION_RESTART,&arm,0,NULL,0,&size)==SPI_STATUS_INVALID_ARG);
 }
 reset();restart_mode=2;assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);task_fn(NULL);assert(deleted==1);
 for(unsigned mode=5;mode<=8;mode++){
 reset();restart_mode=mode;release_failures=2;
 assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);
 assert(!companion_session_take_deep_sleep_request());task_fn(NULL);
 assert(deleted==1&&!has_power&&!web_active);
 assert(companion_session_take_deep_sleep_request()==(mode==5));
 assert(!companion_session_take_deep_sleep_request());
 }
 for(unsigned mode=9;mode<=12;mode++){
 reset();restart_mode=mode;release_failures=2;
 assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);
 assert(!companion_session_take_power_off_request());task_fn(NULL);
 assert(deleted==1&&!has_power&&!web_active);
 assert(companion_session_take_power_off_request()==(mode==9));
 assert(!companion_session_take_power_off_request());
 assert(!companion_session_take_deep_sleep_request());
 }
 for(unsigned action=4;action<=8;++action)for(unsigned mode=9;mode<=12;++mode){
 reset();restart_mode=mode;arm_override=action;release_failures=2;
 assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);
 assert(companion_session_take_c5_request()==COMPANION_C5_ACTION_NONE);task_fn(NULL);
 assert(deleted==1&&!has_power&&!web_active);
 assert(companion_session_take_c5_request()==(mode==9? action-3:0));
 assert(companion_session_take_c5_request()==COMPANION_C5_ACTION_NONE);
 assert(!companion_session_take_power_off_request()&&!companion_session_take_deep_sleep_request());
 }
 reset();restart_mode=1;release_failures=2;
 assert(companion_session_start(COMPANION_TRANSPORT_WEB)==ESP_OK);
 if(setjmp(restart_jump)==0){task_fn(NULL);assert(!"Restart was not reached");}
 assert(release_calls==3&&!has_power&&!web_active);
 puts("Companion ownership retained through transport/power cleanup; failure and reentry passed");
}
"""
with tempfile.TemporaryDirectory(prefix='highboy-session-') as directory:
    path = Path(directory)
    (path / 'session.c').write_text(notice + fixture + source + cases)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(path / 'session.c'), '-o', str(path / 'test')], check=True, timeout=60)
    subprocess.run([str(path / 'test')], check=True, timeout=20)
