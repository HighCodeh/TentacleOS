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

"""Run the real HWP worker with POSIX task/semaphore mocks and UBSan."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/wallpaper"
NOTICE = (SERVICE / "wallpaper_stream.c").read_text().split('#include')[0]
with tempfile.TemporaryDirectory(prefix="wallpaper-worker-") as folder:
    base = Path(folder)
    (base / "freertos").mkdir()
    def write(path, text):
        (base / path).write_text(NOTICE + text)
    write("esp_err.h", """#pragma once
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 257
#define ESP_ERR_INVALID_ARG 258
#define ESP_ERR_INVALID_SIZE 260
#define ESP_ERR_TIMEOUT 263
#define ESP_ERR_NOT_FINISHED 268
static inline const char *esp_err_to_name(int e) {(void)e;return "mock error";}
""")
    write("esp_log.h", "#pragma once\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
    write("esp_heap_caps.h", """#pragma once
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_malloc(n,c) tracked_malloc(n)
#define heap_caps_calloc(n,s,c) tracked_calloc(n,s)
""")
    for path in ("freertos/FreeRTOS.h", "freertos/semphr.h", "freertos/task.h", "sys_prio.h"):
        write(path, "#pragma once\n")
    test = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "esp_err.h"
typedef uint32_t TickType_t;
#define portMAX_DELAY UINT32_MAX
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define SYS_PRIO_BACKGROUND 3
#define SYS_CORE_UI 1
typedef struct {pthread_mutex_t lock;pthread_cond_t cond;int count;} *SemaphoreHandle_t;
static SemaphoreHandle_t semaphore(int count) {
  SemaphoreHandle_t s=calloc(1,sizeof(*s));assert(s);
  pthread_mutex_init(&s->lock,NULL);pthread_cond_init(&s->cond,NULL);s->count=count;return s;
}
static SemaphoreHandle_t xSemaphoreCreateMutex(void) {return semaphore(1);}
static SemaphoreHandle_t xSemaphoreCreateBinary(void) {return semaphore(0);}
static int xSemaphoreTake(SemaphoreHandle_t s,uint32_t wait) {
  (void)wait;pthread_mutex_lock(&s->lock);
  while(!s->count)pthread_cond_wait(&s->cond,&s->lock);
  s->count--;pthread_mutex_unlock(&s->lock);return 1;
}
static void xSemaphoreGive(SemaphoreHandle_t s) {
  pthread_mutex_lock(&s->lock);s->count++;pthread_cond_signal(&s->cond);pthread_mutex_unlock(&s->lock);
}
static void vSemaphoreDelete(SemaphoreHandle_t s) {
  pthread_mutex_destroy(&s->lock);pthread_cond_destroy(&s->cond);free(s);
}
static TickType_t xTaskGetTickCount(void) {
  struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)(t.tv_sec*1000+t.tv_nsec/1000000);
}
static void vTaskDelay(uint32_t ms) {struct timespec t={ms/1000,(ms%1000)*1000000};nanosleep(&t,NULL);}
static void xTaskDelayUntil(uint32_t *deadline,uint32_t period) {
  *deadline+=period;int32_t delay=(int32_t)(*deadline-xTaskGetTickCount());if(delay>0)vTaskDelay(delay);
}
static void vTaskDelete(void *task) {(void)task;pthread_exit(NULL);}
typedef struct {void (*callback)(void *);void *arg;} starter_t;
static void *start_thread(void *value) {
  starter_t start=*(starter_t *)value;free(value);start.callback(start.arg);return NULL;
}
static int xTaskCreatePinnedToCore(void (*callback)(void *),const char *name,unsigned stack,
                                  void *arg,int priority,void *handle,int core) {
  (void)name;(void)handle;assert(stack==4096 && priority==3 && core==1);
  starter_t *start=malloc(sizeof(*start));*start=(starter_t){callback,arg};
  pthread_t task;assert(pthread_create(&task,NULL,start_thread,start)==0);pthread_detach(task);return pdPASS;
}
static atomic_int allocations, allocation_attempt, fail_allocation;
static void *tracked_malloc(size_t size) {if(++allocation_attempt==fail_allocation)return NULL;void *p=malloc(size);if(p)allocations++;return p;}
static void *tracked_calloc(size_t count,size_t size) {if(++allocation_attempt==fail_allocation)return NULL;void *p=calloc(count,size);if(p)allocations++;return p;}
static void tracked_free(void *p) {if(p)allocations--;free(p);}
#define free tracked_free
""" + '#include "' + str(SERVICE / 'wallpaper_stream.c') + '"\n#undef free\n' + r"""
static esp_err_t await_state(wallpaper_stream_t *s,wallpaper_snapshot_t *out) {
  for(int i=0;i<100;i++) {
    esp_err_t result=wallpaper_stream_copy(s,NULL,0,out);
    if(result!=ESP_ERR_NOT_FINISHED)return result;
    vTaskDelay(2);
  }
  assert(!"worker did not publish a result");return ESP_FAIL;
}
int main(int argc,char **argv) {
  assert(argc==2);
  char path[512];snprintf(path,sizeof(path),"%s/sample.hwp",argv[1]);
  uint8_t header[24]={'H','W','P','1',2,0,2,0,24,0,0,0,2,0,0,0};
  uint8_t frame[]={5,0,0,0, 1,4,0,0x34,0x12};
  FILE *f=fopen(path,"wb");assert(f);fwrite(header,1,24,f);fwrite(frame,1,9,f);fwrite(frame,1,9,f);fclose(f);
  for(int round=0;round<12;round++) {
    wallpaper_stream_t *s=NULL;wallpaper_snapshot_t state;uint16_t pixels[4];
    assert(wallpaper_stream_open(path,&s)==ESP_OK);
    assert(await_state(s,&state)==ESP_OK && state.info.width==2 && state.info.frames==2);
    assert(wallpaper_stream_copy(s,pixels,3,&state)==ESP_ERR_INVALID_SIZE);
    assert(wallpaper_stream_copy(s,pixels,4,&state)==ESP_OK && pixels[0]==0x1234 && pixels[3]==0x1234);
    wallpaper_stream_pause(s,true);vTaskDelay(80);
    assert(wallpaper_stream_copy(s,NULL,0,&state)==ESP_OK);uint32_t paused=state.version;
    vTaskDelay(80);assert(wallpaper_stream_copy(s,NULL,0,&state)==ESP_OK && state.version==paused);
    wallpaper_stream_pause(s,false);vTaskDelay(100);
    assert(wallpaper_stream_copy(s,NULL,0,&state)==ESP_OK && state.version>paused);
    wallpaper_stream_close(s);assert(allocations==0);
  }
  for(int n=1;n<=4;n++) {
    fail_allocation=n;allocation_attempt=0;
    wallpaper_stream_t *s=NULL;wallpaper_snapshot_t state;
    int error=wallpaper_stream_open(path,&s);
    if(n==1)assert(error==ESP_ERR_NO_MEM && s==NULL);
    else {assert(error==ESP_OK && await_state(s,&state)==ESP_ERR_NO_MEM);wallpaper_stream_close(s);}
    assert(allocations==0);
  }
  fail_allocation=0;
  for(int n=0;n<10;n++) {
    wallpaper_stream_t *s=NULL;assert(wallpaper_stream_open(path,&s)==ESP_OK);
    wallpaper_stream_close(s);assert(allocations==0);
  }
  wallpaper_stream_t *s=NULL;wallpaper_snapshot_t state;
  f=fopen(path,"wb");fwrite(header,1,24,f);fwrite(frame,1,5,f);fclose(f);
  assert(wallpaper_stream_open(path,&s)==ESP_OK && await_state(s,&state)==ESP_FAIL);
  wallpaper_stream_close(s);assert(allocations==0);
  unlink(path);
  assert(wallpaper_stream_open(path,&s)==ESP_OK && await_state(s,&state)==ESP_FAIL);
  wallpaper_stream_close(s);assert(allocations==0);
  puts("PASS: real wallpaper worker loop/copy/pause/resume, rapid close, truncation, missing file, no leaked PSRAM allocations");
}
"""
    write("test.c", test)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pthread", "-fsanitize=undefined",
                    "-I" + str(base), "-I" + str(SERVICE / "include"), str(base / "test.c"),
                    str(SERVICE / "wallpaper_codec.c"), "-o", str(base / "test")], check=True)
    subprocess.run([str(base / "test"), str(base)], check=True, timeout=20)
