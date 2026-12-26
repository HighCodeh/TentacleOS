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


"""Run the production session lifecycle with USB and board failures."""
from pathlib import Path
import tempfile
import subprocess
ROOT=Path(__file__).resolve().parents[2]
NOTICE="\n".join("//"+line[1:] if line.startswith("#") else line for line in Path(__file__).read_text().split('"""',1)[0].splitlines() if not line.startswith("#!"))+"\n"
fixture=r"""
#ifndef FIXTURE_H
#define FIXTURE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_TIMEOUT 0x107
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define SYS_PRIO_SERVICE_LO 4
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
static int failure, allocations, frees_power, releases, leases, routed, power, uninstalls, delays;
static unsigned clock_ms, power_at_ms;
static int host_creates;
static void (*task)(void*);
static void fake_delay(unsigned ticks);
#define vTaskDelay fake_delay
static void vTaskDelete(void *p) {(void)p;}
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,unsigned stack,void *arg,int priority,void *handle,int core) {
 (void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;
 if(failure==1)return 0;task=fn;return pdPASS;
}
static void *heap_caps_malloc(size_t bytes,int caps) {
 assert((caps&MALLOC_CAP_SPIRAM)!=0);++allocations;
 if(failure==2 && allocations==2)return NULL;return malloc(bytes);
}
static void led_signal_error(void) {}
static void led_signal_info(void) {}
static esp_err_t power_manager_no_sleep_acquire(void) {if(failure==2)return ESP_FAIL;++leases;return ESP_OK;}
static void power_manager_no_sleep_release(void) {--leases;}
static bool busb_host_claim(void) {return failure!=3;}
static void busb_host_release(void) {++releases;}
static bool usb_mux_is_native(void) {return routed;}
static esp_err_t usb_mux_set_host(bool on) {if(on && failure==5)return ESP_FAIL;routed=on;return ESP_OK;}
static bool role;
static esp_err_t husb320_set_host_mode(bool on) {role=on;return ESP_OK;}
static bool husb320_host_mode(void) {return role;}
static esp_err_t husb320_host_attached(bool *attached) {*attached=failure!=12 && !(failure==11 && delays>=2);return ESP_OK;}
static esp_err_t bq25896_host_power_with_limit(bool on,unsigned limit) {assert(limit==500);if(failure==6)return ESP_FAIL;power=on;power_at_ms=clock_ms;return ESP_OK;}
static esp_err_t bq25896_host_power(bool on) {assert(!on);power=0;++frees_power;return ESP_OK;}
typedef struct {bool valid,vbus_present;} battery_snapshot_t;
typedef struct {bool valid;struct {bool adc_valid,boost_fault,thermal_regulation;unsigned vbat_mv;} charger;} battery_charge_snapshot_t;
static bool battery_service_get(battery_snapshot_t *b) {*b=(battery_snapshot_t){.valid=true};return true;}
static bool battery_service_get_charge(battery_charge_snapshot_t *b) {if(failure==7)return false;*b=(battery_charge_snapshot_t){.valid=true,.charger={.adc_valid=true,.vbat_mv=3900}};return true;}
static int64_t esp_timer_get_time(void) {return 1000LL*(clock_ms+1);}

#define portMAX_DELAY 999999U
#define pdTRUE 1
typedef int StaticSemaphore_t;
typedef int *SemaphoreHandle_t;
static SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t*s){*s=0;return s;}
static int xSemaphoreTake(SemaphoreHandle_t s,unsigned ticks){(void)ticks;assert(!*s);*s=1;return 1;}
static void xSemaphoreGive(SemaphoreHandle_t s){assert(*s);*s=0;}
#include "tos_usb_host.h"
#include "usb_app_host.h"
struct usb_app_host {int steps;};
static struct usb_app_host backend;
esp_err_t usb_app_host_create(const tos_usb_config_t*c,usb_app_host_t**h){assert(c->current_ma==500);assert(power && routed && clock_ms-power_at_ms>=350);++host_creates;backend.steps=0;*h=&backend;return failure==4?ESP_FAIL:ESP_OK;}
void usb_app_host_step(usb_app_host_t*h){++h->steps;}
void usb_app_host_snapshot(usb_app_host_t*h,tos_usb_snapshot_t*s){s->device_count=1;s->error=failure==8 && h->steps>1?ESP_FAIL:ESP_OK;}
esp_err_t usb_app_host_destroy(usb_app_host_t*h){assert(h==&backend);++uninstalls;return failure==9 && uninstalls==1?ESP_ERR_TIMEOUT:ESP_OK;}
esp_err_t usb_app_host_submit(usb_app_host_t*h,const tos_usb_request_t*r,const void*d,uint32_t n,uint32_t*t){(void)h;(void)r;(void)d;(void)n;*t=1;return ESP_OK;}
esp_err_t usb_app_host_collect(usb_app_host_t*h,uint32_t t,tos_usb_result_t*r,void*d,uint32_t n){(void)h;(void)t;(void)r;(void)d;(void)n;return ESP_OK;}
esp_err_t usb_app_host_cancel(usb_app_host_t*h,uint32_t t){(void)h;(void)t;return ESP_OK;}
#endif
"""
harness=r"""
#include "usb_app_session.c"
static void fake_delay(unsigned ticks){clock_ms+=ticks;++delays;if(delays>12 || (failure==10 && delays==2))atomic_store(&s_stop,true);}
int main(void){
 for(failure=0;failure<=12;++failure){
  delays=0;clock_ms=0;power_at_ms=0;host_creates=0;uninstalls=0;leases=0;power=0;routed=0;releases=0;
  tos_usb_config_t config={0};uint32_t session=0;void*owner=(void*)1;
  esp_err_t error=usb_app_session_start(owner,&config,&session);
  if(failure==1){assert(error==ESP_ERR_NO_MEM);continue;}
  assert(error==ESP_OK && session);
  assert(usb_app_session_stop((void*)2,session)==ESP_ERR_INVALID_STATE);
  tos_usb_snapshot_t snapshot;
  assert(usb_app_session_snapshot(owner,session,&snapshot)==ESP_OK && snapshot.state==TOS_USB_STARTING);
  uint32_t second;assert(usb_app_session_start(owner,&config,&second)==ESP_ERR_INVALID_STATE);
  task(NULL);
  assert(usb_app_session_snapshot(owner,session,&snapshot)==ESP_OK);
  if(failure==0 || failure==9 || failure==10 || failure==12)assert(snapshot.error==ESP_OK);else assert(snapshot.state==TOS_USB_ERROR);
  char stage[64];
  assert(usb_app_session_diagnostics(owner,session,stage,sizeof(stage))==ESP_OK);
  if(failure==3)assert(!strcmp(stage,"USB ownership"));
  if(failure==4)assert(!strcmp(stage,"USB host driver"));
  if(failure==5)assert(!strcmp(stage,"USB routing"));
  if(failure==6)assert(!strcmp(stage,"USB power output"));
  if(failure==7)assert(!strcmp(stage,"Battery telemetry unavailable"));
  char tiny[1]={'x'};assert(usb_app_session_diagnostics(owner,session,tiny,1)==ESP_OK && tiny[0]==0);
  assert(usb_app_session_diagnostics((void*)2,session,stage,sizeof(stage))==ESP_ERR_INVALID_STATE);
  assert(!leases && !power && !routed && !role && !s_host);
  if(failure==9)assert(uninstalls==2);
  if(failure>=10)assert(host_creates==0);
  if(failure==11)assert(!strcmp(stage,"USB power stabilization"));
  assert(usb_app_session_stop(owner,session)==ESP_OK);
  assert(usb_app_session_snapshot(owner,session,&snapshot)==ESP_ERR_INVALID_STATE);
  usb_app_session_cancel_owner(owner);
 }
 puts("PASS: generic USB session ownership, power/route/task failures, stop and retried cleanup");
}
"""
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory);(work/'fixture.h').write_text(NOTICE+fixture)
    for header in ['esp_err.h','esp_heap_caps.h','esp_log.h','esp_timer.h','freertos/FreeRTOS.h','freertos/task.h','freertos/semphr.h','battery_service.h','bq25896.h','husb320.h','led_control.h','power_manager.h','sys_prio.h','tusb_desc.h']:
        p=work/header;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(NOTICE+'#include "fixture.h"\n')
    (work/'test.c').write_text(NOTICE+harness)
    component=ROOT/'firmware_p4/components/Service/usb_app_session'
    driver=ROOT/'firmware_p4/components/Drivers/usb_app_host'
    abi=ROOT/'firmware_p4/components/Service/app_runtime/include'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined','-I'+str(work),'-I'+str(component),'-I'+str(component/'include'),'-I'+str(driver/'include'),'-I'+str(abi),str(work/'test.c'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
