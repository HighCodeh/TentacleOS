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

"""Exercise checked C5 session teardown with real state transitions."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_c5/components/Service/spi_bridge/session_manager.c').read_text()
def function(signature):
 start=source.index(signature);return source[start:source.index('\n}',start)+2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef int esp_err_t;typedef int spi_id_t;typedef void *SemaphoreHandle_t;
typedef void(*session_kill_cb_t)(spi_id_t);typedef esp_err_t(*session_stop_cb_t)(spi_id_t);
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NOT_FOUND 2
#define SPI_SESSION_INVALID_ID 0
#define portMAX_DELAY 100
static void log_ignore(const char *format,...){(void)format;}
#define ESP_LOGI(tag,...) log_ignore(__VA_ARGS__)
#define ESP_LOGW(tag,...) log_ignore(__VA_ARGS__)
static bool held;static int failures,calls,legacy_calls;static uint32_t next_id;
static void xSemaphoreTake(void *lock,int delay){(void)lock;(void)delay;assert(!held);held=true;}
static void xSemaphoreGive(void *lock){(void)lock;assert(held);held=false;}
static uint32_t esp_random(void){return ++next_id;}
static uint64_t esp_timer_get_time(void){return 100;}
bool session_manager_is_active(void);
uint32_t session_manager_start_checked(spi_id_t op,session_stop_cb_t cb);
uint32_t session_manager_start(spi_id_t op,session_kill_cb_t cb);
esp_err_t session_manager_stop(uint32_t id);
static int cleanup(spi_id_t op){assert(op==0x261&&!held);assert(session_manager_is_active());calls++;if(failures){failures--;assert(session_manager_start_checked(op,cleanup)==0);return 3;}return 0;}
static void legacy(spi_id_t op){assert(op==1&&!held);assert(session_manager_is_active());assert(session_manager_start(1,legacy)==0);assert(session_manager_start_checked(0x261,cleanup)==0);assert(session_manager_stop(next_id)==ESP_ERR_INVALID_STATE);legacy_calls++;}
"""
state=source[source.index('typedef struct {'):source.index('static uint32_t generate_session_id')].replace('= NULL','= 0')
names=['static uint32_t generate_session_id','static esp_err_t close_active_locked','static uint32_t start_session','uint32_t session_manager_start(','uint32_t session_manager_start_checked','esp_err_t session_manager_stop','bool session_manager_is_active']
test=r"""
int main(void){
 s_mutex=(void*)1;uint32_t id=session_manager_start_checked(0x261,cleanup);assert(id&&session_manager_is_active());
 failures=2;assert(session_manager_stop(id)==3);assert(s_session.id==id&&s_session.is_stopping&&!s_session.is_cleanup_running);
 assert(session_manager_start(1,legacy)==0);assert(s_session.id==id&&!legacy_calls&&calls==2);
 assert(session_manager_stop(id)==0);assert(!session_manager_is_active()&&calls==3);
 assert(session_manager_stop(id)==ESP_ERR_NOT_FOUND);
 id=session_manager_start(1,legacy);assert(id);assert(session_manager_stop(id)==0&&legacy_calls==1);assert(!session_manager_is_active());
 id=session_manager_start(1,legacy);assert(id);uint32_t replacement=session_manager_start_checked(0x261,cleanup);assert(replacement&&replacement!=id&&legacy_calls==2);assert(session_manager_stop(replacement)==0);
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory);(path/'test.c').write_text(source.split('#include')[0]+fixture+state+'\n'.join(function(n) for n in names)+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('Checked and legacy C5 cleanup preserve ownership, reject reentry and call outside mutex')

concurrent_fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>
typedef int esp_err_t;typedef int spi_id_t;typedef void *SemaphoreHandle_t;
typedef void(*session_kill_cb_t)(spi_id_t);typedef esp_err_t(*session_stop_cb_t)(spi_id_t);
typedef struct {uint32_t session_id,seq;} spi_stream_meta_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NOT_FOUND 2
#define ESP_ERR_INVALID_ARG 3
#define ESP_ERR_INVALID_SIZE 4
#define ESP_ERR_NO_MEM 5
#define SPI_SESSION_INVALID_ID 0
#define SPI_MAX_PAYLOAD 255
#define SPI_SESSION_WINDOW 64
#define DROP_LOG_INTERVAL 100
#define portMAX_DELAY 100
static void log_ignore(const char *format,...){(void)format;}
#define ESP_LOGI(tag,...) log_ignore(__VA_ARGS__)
#define ESP_LOGW(tag,...) log_ignore(__VA_ARGS__)
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t ready_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready_cond=PTHREAD_COND_INITIALIZER;
static bool ready;static uint32_t next_id,active_id;static pthread_t producer;
static void xSemaphoreTake(void *lock,int delay){(void)lock;(void)delay;assert(!pthread_mutex_lock(&mutex));}
static void xSemaphoreGive(void *lock){(void)lock;assert(!pthread_mutex_unlock(&mutex));}
static uint32_t esp_random(void){return ++next_id;}
static uint64_t esp_timer_get_time(void){return 100;}
static bool spi_bridge_stream_push(spi_id_t op,const uint8_t *bytes,uint8_t length){(void)op;(void)bytes;(void)length;assert(false);return false;}
esp_err_t session_manager_try_emit(uint32_t id,const uint8_t *bytes,uint8_t length);
static void *receive_callback(void *unused){
 (void)unused;pthread_mutex_lock(&ready_mutex);
 while(!ready)pthread_cond_wait(&ready_cond,&ready_mutex);
 pthread_mutex_unlock(&ready_mutex);
 const uint8_t byte=1;
 assert(session_manager_try_emit(active_id,&byte,1)==ESP_ERR_INVALID_STATE);
 return NULL;
}
static void radio_stop(spi_id_t op){
 assert(op==1);pthread_mutex_lock(&ready_mutex);ready=true;
 pthread_cond_signal(&ready_cond);pthread_mutex_unlock(&ready_mutex);
 assert(!pthread_join(producer,NULL));
}
"""
concurrent_test=r"""
int main(void){
 s_mutex=&mutex;
 for(int iteration=0;iteration<100;iteration++){
  ready=false;active_id=session_manager_start(1,radio_stop);assert(active_id);
  assert(!pthread_create(&producer,NULL,receive_callback,NULL));
  assert(session_manager_stop(active_id)==ESP_OK);
  assert(!session_manager_is_active());
 }
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 code=source.split('#include')[0]+concurrent_fixture+state+'\n'.join(function(n) for n in names+['esp_err_t session_manager_try_emit'])+concurrent_test
 (path/'concurrent.c').write_text(code)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-pthread','-fsanitize=address,undefined',str(path/'concurrent.c'),'-o',str(path/'concurrent')],check=True)
 subprocess.run([str(path/'concurrent')],check=True,timeout=10)
print('Legacy radio stop drains a concurrent RX emitter without deadlock in 100 rounds')
