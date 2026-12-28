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


"""Run the production spectrum owner/worker with USB/power fault injection."""
from pathlib import Path
import subprocess
import os
import shlex
import tempfile
ROOT = Path(__file__).resolve().parents[2]
fixture = r"""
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
#define ESP_ERR_NOT_SUPPORTED 0x106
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
#define MALLOC_CAP_INTERNAL 4
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
static int failure, allocations, frees_power, releases, leases, routed, power, uninstalls, delays;
static void (*task)(void*);
static void fake_delay(unsigned ticks);
#define vTaskDelay fake_delay
static void vTaskDeleteWithCaps(void *p) {(void)p;}
static int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void*),const char *name,unsigned stack,void *arg,int priority,void *handle,int core,unsigned caps) {
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 (void)name;(void)stack;(void)arg;(void)priority;(void)handle;(void)core;
 if(failure==1) return 0;
 task=fn;
 return pdPASS;
}
static size_t heap_caps_get_free_size(int caps) {
 assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
 return failure==8 ? 8192 : 131072;
}
static void *heap_caps_malloc(size_t bytes,int caps) {
 assert((caps&MALLOC_CAP_SPIRAM)!=0);++allocations;
 if(failure==2 && allocations==2) return NULL;
 return malloc(bytes);
}
static void led_signal_error(void) {}
static void led_signal_info(void) {}
static esp_err_t power_manager_no_sleep_acquire(void) {++leases;return ESP_OK;}
static void power_manager_no_sleep_release(void) {--leases;}
static bool busb_host_claim(void) {return failure!=3;}
static void busb_host_release(void) {++releases;}
static bool usb_mux_is_native(void) {return routed;}
static esp_err_t usb_mux_set_host(bool on) {routed=on;return ESP_OK;}
static bool role;
static esp_err_t husb320_set_host_mode(bool on) {role=on;return ESP_OK;}
static bool husb320_host_mode(void) {return role;}
static esp_err_t husb320_host_attached(bool *attached) {*attached=failure!=9;return ESP_OK;}
static esp_err_t bq25896_host_power_with_limit(bool on,unsigned limit) {assert(limit==1400);power=on;return failure==7?ESP_ERR_INVALID_STATE:ESP_OK;}
static esp_err_t bq25896_host_power(bool on) {assert(!on);power=0;++frees_power;return ESP_OK;}
typedef struct {bool valid,vbus_present;} battery_snapshot_t;
typedef struct {bool valid;struct {bool adc_valid,boost_fault,thermal_regulation;unsigned vbat_mv;} charger;} battery_charge_snapshot_t;
static bool battery_service_get(battery_snapshot_t *b) {*b=(battery_snapshot_t){.valid=true};return true;}
static bool battery_service_get_charge(battery_charge_snapshot_t *b) {*b=(battery_charge_snapshot_t){.valid=true,.charger={.adc_valid=true,.vbat_mv=3900}};return true;}
static int64_t esp_timer_get_time(void) {return 1000LL*(delays+1);}
typedef void *esp_rtl_sdr_handle_t;
typedef int esp_rtl_sdr_event_t;
#define ESP_RTL_SDR_EVT_IQ_BLOCK 4
#define ESP_RTL_SDR_DELIVERY_CALLBACK 1
#define ESP_RTL_SDR_DELIVERY_READ 2
#define ESP_RTL_SDR_PROFILE_BLOG_V3 2
#define ESP_RTL_SDR_ERR_TIMEOUT 0x12a08
#define ESP_RTL_SDR_STATE_FAULT 4
static uint8_t iq_data[1024];
typedef struct {const uint8_t *data;size_t bytes;} esp_rtl_sdr_iq_block_t;
typedef struct {bool present;} esp_rtl_sdr_device_info_t;
typedef struct {size_t transfer_bytes,transfer_count,pull_ring_bytes;int delivery_mode,usb_task_priority,usb_task_core_id;void (*event_cb)(int,const void*,void*);} esp_rtl_sdr_config_t;
static esp_rtl_sdr_config_t config;
static void esp_rtl_sdr_config_default(esp_rtl_sdr_config_t *c) {memset(c,0,sizeof(*c));}
static esp_err_t esp_rtl_sdr_install(const esp_rtl_sdr_config_t *c,void **handle) {config=*c;*handle=&config;return failure==4?ESP_FAIL:ESP_OK;}
static esp_err_t esp_rtl_sdr_uninstall(void *handle) {assert(handle);++uninstalls;if(failure==6 && uninstalls==1)return ESP_ERR_TIMEOUT;return ESP_OK;}
static esp_err_t esp_rtl_sdr_get_device_info(void *h,esp_rtl_sdr_device_info_t *i) {(void)h;i->present=true;return ESP_OK;}
#define ESP_RTL_SDR_GAIN_MODE_AUTO 0
static esp_err_t esp_rtl_sdr_set_tuner_gain_mode(void *h,int mode){(void)h;assert(mode==ESP_RTL_SDR_GAIN_MODE_AUTO);return failure==14?ESP_FAIL:ESP_OK;}
static esp_err_t esp_rtl_sdr_set_tuner_gain(void *h,int gain){(void)h;assert(gain==297);return failure==16?ESP_FAIL:ESP_OK;}
static esp_err_t esp_rtl_sdr_set_bias_tee(void *h,bool on) {(void)h;assert(!on);return ESP_OK;}
static esp_err_t esp_rtl_sdr_start_hz(void *h,uint32_t frequency,uint32_t rate) {(void)h;assert((frequency==433920000 && rate==1024000)||(frequency==1090000000&&rate==2000000));return failure==5?ESP_FAIL:ESP_OK;}
static int esp_rtl_sdr_get_state(void *h) {(void)h;memset(iq_data,128,sizeof(iq_data));esp_rtl_sdr_iq_block_t iq={iq_data,sizeof(iq_data)};if(config.event_cb)config.event_cb(4,&iq,NULL);return 2;}
typedef struct {uint32_t slot_starve_blocks,ring_overrun_blocks,pull_lock_miss_blocks;} esp_rtl_sdr_metrics_t;
static unsigned received_blocks;
static int esp_rtl_sdr_get_profile(void *h){(void)h;return failure==11?0:ESP_RTL_SDR_PROFILE_BLOG_V3;}
static esp_err_t esp_rtl_sdr_get_metrics(void *h,esp_rtl_sdr_metrics_t *m){(void)h;*m=(esp_rtl_sdr_metrics_t){.ring_overrun_blocks=failure==13?2:0};return ESP_OK;}
static esp_err_t esp_rtl_sdr_read(void *h,uint8_t *bytes,size_t capacity,unsigned timeout,size_t *length){(void)h;assert(capacity==8192&&timeout==10);if(failure==12)return ESP_FAIL;memset(bytes,128,capacity);*length=capacity;return ESP_OK;}
static void consume(const uint8_t *bytes,size_t length,uint32_t drops,void *context){assert(bytes&&length==8192&&context==(void*)3);assert(drops==(failure==13?2U:0U));received_blocks++;}
static esp_err_t esp_rtl_sdr_get_last_error(void *h) {(void)h;return ESP_FAIL;}
#endif
"""
harness = r"""
#include "sdr_spectrum.c"
static void fake_delay(unsigned ticks) {(void)ticks;++delays;if(delays>=9 || (failure==9 && delays>=2))atomic_store(&s_stop,true);}
int main(void) {
 for(failure=0;failure<=16;++failure) {
  memset(&config,0,sizeof(config));received_blocks=0;task=NULL;allocations=frees_power=releases=leases=routed=power=uninstalls=delays=0;
  uint32_t id=0;void *owner=(void*)1;sdr_spectrum_config_t stream={.center_hz=1090000000,.sample_rate_hz=2000000,.require_r820t2=true,.configure_gain=true,.manual_gain=failure>=15,.gain_tenth_db=297,.on_iq=consume,.context=(void*)3};
  esp_err_t e=failure>=10?sdr_spectrum_start_config(owner,&stream,&id):sdr_spectrum_start(owner,&id);
  if(failure==1) {assert(e==ESP_ERR_NO_MEM && id==0);continue;}
  assert(e==ESP_OK && id!=0);
  uint32_t rejected=0;assert(sdr_spectrum_start((void*)2,&rejected)==ESP_ERR_INVALID_STATE);
  assert(sdr_spectrum_stop((void*)2,id)==ESP_ERR_INVALID_STATE);
  task(NULL);
  sdr_spectrum_frame_t frame;assert(sdr_spectrum_poll(owner,id,&frame)==ESP_OK);
  if(failure==0 || failure==6 || failure==10 || failure==13 || failure==15)assert(frame.sequence>0);
  else if(failure==9)assert(frame.error==ESP_OK && uninstalls==0 && allocations==3 && frees_power==0);
  else assert(frame.error!=ESP_OK);
  if(failure==10||failure==13)assert(received_blocks>0&&config.delivery_mode==ESP_RTL_SDR_DELIVERY_READ&&config.pull_ring_bytes==262144);
  if(failure==11)assert(frame.error==ESP_ERR_NOT_SUPPORTED&&!received_blocks);
  if(failure==12||failure==14||failure==16)assert(!received_blocks);
  assert(!power && !routed && !role && leases==0 && s_iq==NULL);
  if(failure==6) assert(uninstalls==2);
  if(failure==7) assert(frees_power==1);
  char diagnostic[48], tiny[2];
  assert(sdr_spectrum_diagnostics(owner,id,diagnostic,sizeof(diagnostic))==ESP_OK);
  assert(sdr_spectrum_diagnostics((void*)2,id,diagnostic,sizeof(diagnostic))==ESP_ERR_INVALID_STATE);
  assert(sdr_spectrum_diagnostics(owner,id,tiny,sizeof(tiny))==ESP_OK && tiny[1]==0);
  if(failure==7) {assert(sdr_spectrum_diagnostics(owner,id,diagnostic,sizeof(diagnostic))==ESP_OK); assert(strcmp(diagnostic,"USB power output")==0);}
  if(failure==8) {assert(uninstalls==0);assert(sdr_spectrum_diagnostics(owner,id,diagnostic,sizeof(diagnostic))==ESP_OK);assert(strcmp(diagnostic,"Internal memory reserve")==0);}
  esp_rtl_sdr_iq_block_t invalid={NULL,1024}; receive_event(ESP_RTL_SDR_EVT_IQ_BLOCK,&invalid,NULL);
  assert(sdr_spectrum_stop(owner,id)==ESP_OK);
  assert(sdr_spectrum_poll(owner,id,&frame)==ESP_ERR_INVALID_STATE);
  sdr_spectrum_cancel_owner(owner);
 }
 puts("PASS: owner isolation, failed task/allocation/claim/install/start/power, memory admission, bounded diagnostics, R820T2 rejection, configured IQ pull/drop reporting and retained cleanup");
}
"""
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory)
    (work/'fixture.h').write_text(fixture)
    for header in ['esp_err.h','esp_heap_caps.h','esp_log.h','esp_timer.h','esp_rtl_sdr.h','freertos/FreeRTOS.h','freertos/task.h','freertos/idf_additions.h','battery_service.h','bq25896.h','husb320.h','led_control.h','power_manager.h','sys_prio.h','tusb_desc.h']:
        p=work/header;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "fixture.h"\n')
    (work/'test.c').write_text(harness)
    component=ROOT/'firmware_p4/components/Service/sdr_spectrum'
    subprocess.run(shlex.split(os.environ.get('CC','cc'))+['-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-function',*(['-fsanitize=address,undefined'] if os.name!='nt' else []),'-I'+str(work),'-I'+str(component),'-I'+str(component/'include'),str(work/'test.c'),str(component/'sdr_fft.c'),'-lm','-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True)
