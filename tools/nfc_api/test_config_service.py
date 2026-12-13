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


"""Exercise production NFC configuration worker with deterministic driver failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=ROOT/'firmware_p4/components/Service/nfc_config/nfc_config_service.c'
production='\n'.join(line for line in source.read_text().splitlines() if not line.startswith('#include'))
fixture=r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "nfc_config_service.h"
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define pdPASS 1
#define pdMS_TO_TICKS(value) (value)
#define SYS_PRIO_SERVICE_LO 4
#define SYS_CORE_RADIO 0
#define RF_FRONTEND_NFC_13MHZ 2
typedef struct {int unused;} highboy_nfc_config_t;
#define HIGHBOY_NFC_CONFIG_DEFAULT() ((highboy_nfc_config_t){0})
typedef struct {uint32_t guard_time_us,fdt_min_us;bool validate_fdt;} nfc_poller_timing_t;
static nfc_poller_timing_t timing={777,123,true};
static nfc_poller_timing_t nfc_poller_get_timing(void){return timing;}
static void nfc_poller_set_timing(uint32_t guard,uint32_t fdt,bool validate){timing=(nfc_poller_timing_t){guard,fdt,validate};}
static int mode,leases,reserved,field,off_calls,releases,step,delays;
static int owner,other;
static void (*task)(void*);
static void led_signal_info(void){}
static void led_signal_warning(void){}
static void led_signal_error(void){}
static int xTaskCreatePinnedToCore(void(*fn)(void*),const char *name,int stack,void *arg,int priority,void *handle,int core){
 (void)name;assert(stack==4096&&arg==NULL&&priority==4&&handle==NULL&&core==0);task=fn;return mode!=1;
}
static esp_err_t power_manager_no_sleep_acquire(void){if(mode==2)return 9;leases++;return ESP_OK;}
static esp_err_t power_manager_no_sleep_release(void){assert(!reserved&&!field);if(mode==7&&releases++==0)return 10;leases--;return ESP_OK;}
static esp_err_t rf_frontend_reserve(int value){assert(value==2&&leases==1);if(mode==3)return 8;reserved++;return ESP_OK;}
static esp_err_t rf_frontend_unreserve(int value){assert(value==2&&!field);reserved--;return ESP_OK;}
static esp_err_t highboy_nfc_init(const highboy_nfc_config_t *config){(void)config;assert(reserved==1);return mode==4?7:ESP_OK;}
static esp_err_t highboy_nfc_field_on(void){assert(reserved==1);field=1;return ESP_OK;}
static esp_err_t highboy_nfc_field_off(void){assert(reserved==1);off_calls++;if(mode==6&&off_calls==3)return 6;field=0;return ESP_OK;}
static esp_err_t highboy_nfc_ping(uint8_t *id){*id=6;return ESP_OK;}
static esp_err_t highboy_nfc_measure_amplitude_checked(uint8_t *value){assert(field);*value=19;return mode==5?5:ESP_OK;}
static esp_err_t highboy_nfc_get_regulator(uint16_t *mv,bool *limit,bool *manual,uint8_t *raw){(void)raw;*mv=3300;*limit=false;*manual=false;return ESP_OK;}
static esp_err_t highboy_nfc_adjust_regulator_auto(void){return ESP_OK;}
static void vTaskDelete(void *arg){assert(arg==NULL);}
static void vTaskDelay(int milliseconds){
 assert(++delays<20);nfc_config_status_t status;assert(nfc_config_service_status(&owner,&status)==ESP_OK);
 if(milliseconds==100){assert(status.running&&status.stopping);return;}
 if(step++==0){
  assert(status.ready&&!status.busy);
  assert(status.guard_time_us==777&&status.fdt_min_us==123&&status.validate_fdt);
  if(mode>=8){
   assert(nfc_config_service_request(&owner,(nfc_config_operation_t)(NFC_CONFIG_POLL_SLOW+mode-8))==ESP_OK);
   return;
  }
  assert(nfc_config_service_request(&other,NFC_CONFIG_FIELD_ON)==ESP_ERR_INVALID_STATE);
  assert(nfc_config_service_request(&owner,NFC_CONFIG_DIAGNOSTIC)==ESP_OK);
  assert(nfc_config_service_request(&owner,NFC_CONFIG_FIELD_ON)==ESP_ERR_INVALID_STATE);
 }else{
  assert(status.revision==1&&!status.busy);
  if(mode>=8){
   const uint32_t expected[]={5000,1000,0};
   assert(status.guard_time_us==expected[mode-8]);
   assert(status.fdt_min_us==0&&!status.validate_fdt);
   assert(!status.diagnostic_valid);
   assert(nfc_config_service_stop(&owner)==ESP_OK);
   return;
  }
  assert(status.diagnostic_valid==(mode!=5));
  if(status.diagnostic_valid)assert(status.identity==6&&status.amplitude==19&&status.regulator_mv==3300);
  assert(nfc_config_service_stop(&owner)==ESP_OK);
 }
}
"""
test=r"""
int main(int argc,char **argv){
 assert(argc==2);mode=atoi(argv[1]);
 assert(nfc_config_service_start(NULL)==ESP_ERR_INVALID_ARG);
 int error=nfc_config_service_start(&owner);
 if(mode==1){assert(error==ESP_ERR_NO_MEM&&!nfc_config_service_is_active(NULL));return 0;}
 assert(error==ESP_OK&&nfc_config_service_is_active(&owner));
 assert(nfc_config_service_start(&other)==ESP_ERR_INVALID_STATE);
 assert(nfc_config_service_stop(&other)==ESP_ERR_INVALID_STATE);
 task(NULL);
 assert(!nfc_config_service_is_active(NULL)&&!reserved&&!field&&!leases);
 nfc_config_status_t status;assert(nfc_config_service_status(&owner,&status)==ESP_OK);
 assert(!status.running&&!status.busy&&!status.stopping);
 if(mode==2||mode==3||mode==4)assert(status.error!=ESP_OK);
 if(mode==4)assert(off_calls>=1);
 if(mode==5)assert(!status.diagnostic_valid&&status.error==5);
 if(mode==6)assert(off_calls>=4&&status.error==6);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'esp_err.h').write_text('typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n#define ESP_ERR_NO_MEM 3\n')
 (p/'test.c').write_text(source.read_text().split('#include')[0]+fixture+production+test)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(p),'-I'+str(source.parent/'include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 for mode in range(11):subprocess.run([str(p/'test'),str(mode)],check=True,timeout=5)
print('NFC config ownership, start failures, checked diagnostics, cancellation and cleanup retries passed')
