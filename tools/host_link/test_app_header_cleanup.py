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

"""Exercise the production app adapter against partial SPI opens and foreign ownership."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'firmware_p4/components/Service/app_runtime/tos_api_header.c').read_text()
notice=source.split('#include')[0]
body=source[source.index('#define HEADER_GATE_MS'):]
prefix=r"""
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NOT_SUPPORTED 3
#define ESP_ERR_TIMEOUT 4
#define TOS_CAP_HEADER 0x100
#define TOS_HEADER_TRANSFER_MAX 64
#define ESP_LOGI(tag,...) ((void)(tag))
#define ESP_LOGW(tag,...) ((void)(tag))
#define ESP_LOGE(tag,...) ((void)(tag))
#define pdMS_TO_TICKS(ms) (ms)
typedef struct {uint32_t clock_hz;uint8_t cs_pin,control_pin,mode;} header_spi_config_t;
typedef header_spi_config_t tos_header_spi_config_t;
typedef struct {esp_err_t (*spi_open)(const tos_header_spi_config_t*,uint32_t*);esp_err_t (*spi_transfer)(uint32_t,const uint8_t*,uint8_t*,size_t);esp_err_t (*gpio_write)(uint32_t,uint8_t,bool);esp_err_t (*close)(uint32_t);} tos_header_api_t;
static bool active,partial;static int open_error,close_error,opens,closes;static int owner;
static bool should_stop(void){return false;}
static struct {bool (*should_stop)(void);} api={should_stop};
static void *tos_app_ctx_current(void){return &owner;}
static bool tos_app_cap_check(int cap){(void)cap;return true;}
static void *xTaskGetCurrentTaskHandle(void){return &owner;}
static bool host_local_rf_is_ready(void){return true;}
static bool host_local_rf_lock(int ms){(void)ms;return true;}
static void host_local_rf_unlock(void){}
#define tos_api_get() (&api)
static void led_signal_info(void){}
static void led_signal_error(void){}
static void led_signal_warning(void){}
static void vTaskDelay(int ms){(void)ms;close_error=0;}
static bool header_spi_is_active(void){return active;}
static int header_spi_open(const header_spi_config_t *config){(void)config;opens++;active=partial||!open_error;return open_error;}
static int header_spi_close(void){closes++;if(!close_error)active=false;return close_error;}
static int header_spi_transfer(const uint8_t *tx,uint8_t *rx,size_t length){memcpy(rx,tx,length);return 0;}
static int header_spi_write(uint8_t pin,bool level){(void)pin;(void)level;return 0;}
static int host_local_rf_call(int (*callback)(void*),void *context){return callback(context);}
"""
tests=r"""
int main(void){
 tos_header_spi_config_t config={1000000,9,7,0};uint32_t session=42;
 active=true;assert(open_session(&config,&session)==ESP_ERR_INVALID_STATE&&session==0&&opens==0&&!s_owner);tos_api_header_cancel_owner(&owner);assert(closes==0&&active);
 active=false;open_error=ESP_ERR_INVALID_STATE;partial=false;assert(open_session(&config,&session)==open_error&&!s_owner);tos_api_header_cancel_owner(&owner);assert(closes==0);
 partial=true;assert(open_session(&config,&session)==open_error&&s_owner==&owner&&session==0&&active);
 int count=opens;assert(open_session(&config,&session)==ESP_ERR_INVALID_STATE&&opens==count);
 close_error=ESP_ERR_TIMEOUT;tos_api_header_cancel_owner(&owner);assert(closes==2&&!active&&!s_owner);
 open_error=0;assert(open_session(&config,&session)==0&&session&&s_owner);assert(close_session(session)==0&&!active&&!s_owner);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
 path=Path(directory)
 (path/'test.c').write_text(notice+prefix+body+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
print('App header cleanup retains failed-open ownership and respects foreign sessions')
