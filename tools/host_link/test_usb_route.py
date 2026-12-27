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

"""Exercise USB routing lease and asynchronous restoration using production service."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Service/host_link/host_link_usb_route.c'
notice=source.read_text().split('#include')[0]
fixture=r"""
#include <assert.h>
#include "host_link_usb_route.h"
#include "companion_session.h"
#include "spi_protocol.h"
static bool exclusive=true, idle=true;
static int transport=1;
static bool native, requested, host, hid, msc, voice;
static int result, cdc_error, leases, calls, acquire_error, release_error, warnings;
esp_err_t power_manager_no_sleep_acquire(void){if(acquire_error)return acquire_error;leases++;return ESP_OK;}
esp_err_t power_manager_no_sleep_release(void){if(release_error)return release_error;leases--;assert(leases>=0);return ESP_OK;}
void led_signal_warning(void){warnings++;}
void led_signal_info(void){}
bool busb_host_owned(void){return host;}
bool busb_hid_is_exposed(void){return hid;}
bool busb_msc_is_exposed(void){return msc;}
bool busb_voice_is_exposed(void){return voice;}
bool usb_mux_is_native(void){return native;}
esp_err_t usb_mux_result(void){return result;}
esp_err_t usb_mux_request_native(bool value){requested=value;calls++;result=ESP_ERR_NOT_FINISHED;return ESP_OK;}
esp_err_t host_link_cdc_init(void){return cdc_error;}
static void finish(void){native=requested;result=ESP_OK;host_usb_route_tick();}
int main(void){
 acquire_error=7;assert(host_usb_route_request(true)==7&&leases==0&&!host_usb_route_is_active());acquire_error=0;
 host=true;assert(host_usb_route_request(true)==ESP_ERR_INVALID_STATE&&leases==0);host=false;
 hid=true;assert(host_usb_route_request(true)==ESP_ERR_INVALID_STATE);hid=false;
 assert(host_usb_route_request(true)==ESP_OK&&leases==1&&host_usb_route_is_pending());
 assert(host_usb_route_request(false)==ESP_ERR_INVALID_STATE);finish();
 assert(native&&host_usb_route_is_active()&&!host_usb_route_is_pending());
 host_usb_route_stop();assert(host_usb_route_is_pending()&&leases==1);finish();host_usb_route_stop();
 assert(!native&&!host_usb_route_is_active()&&leases==0);
 assert(host_usb_route_request(true)==ESP_OK);host_usb_route_stop();assert(calls==3);finish();host_usb_route_stop();finish();host_usb_route_stop();assert(!native&&leases==0);
 cdc_error=9;assert(host_usb_route_request(true)==ESP_OK);finish();assert(host_usb_route_result()==9&&host_usb_route_is_pending());host_usb_route_stop();finish();host_usb_route_stop();assert(!native&&leases==0);
 cdc_error=0;native=true;assert(host_usb_route_request(false)==ESP_OK);finish();host_usb_route_stop();finish();host_usb_route_stop();assert(native&&leases==0);
 uint8_t out[8],value=0;
 host_rf_request_t request={.command=SPI_ID_HOST_USB_ROUTE_STATUS,.out=out,.capacity=8};
 assert(host_usb_route_handle(&request)==SPI_STATUS_OK&&request.out_length==8&&out[0]==1);
 request.capacity=7;assert(host_usb_route_handle(&request)==SPI_STATUS_INVALID_ARG);request.capacity=8;
 request.command=SPI_ID_HOST_USB_ROUTE_SET;request.payload=&value;request.length=1;
 exclusive=false;assert(host_usb_route_handle(&request)==SPI_STATUS_BUSY);exclusive=true;
 transport=0;assert(host_usb_route_handle(&request)==SPI_STATUS_BUSY);transport=1;
 int previous_calls=calls;
 idle=false;
 for(unsigned poll=0;poll<3;++poll){
   assert(host_usb_route_handle(&request)==SPI_STATUS_BUSY&&request.out_length==0);
   assert(!host_usb_route_is_active()&&leases==0&&previous_calls==calls);
 }
 request.command=SPI_ID_HOST_USB_ROUTE_STATUS;request.length=0;
 assert(host_usb_route_handle(&request)==SPI_STATUS_OK&&request.out_length==8);
 assert(out[1]==native&&out[2]==0&&!out[3]&&calls==previous_calls&&leases==0);
 request.command=SPI_ID_HOST_USB_ROUTE_SET;request.length=1;
 idle=true;
 value=2;assert(host_usb_route_handle(&request)==SPI_STATUS_INVALID_ARG);value=0;
 assert(host_usb_route_handle(&request)==SPI_STATUS_OK);finish();host_usb_route_stop();finish();host_usb_route_stop();
 assert(leases==0);
 assert(host_usb_route_request(false)==ESP_OK);finish();host_usb_route_stop();finish();
 release_error=8;int previous_warnings=warnings;
 host_usb_route_stop();host_usb_route_stop();
 assert(host_usb_route_is_active()&&leases==1&&warnings==previous_warnings+1);
 release_error=0;host_usb_route_stop();assert(!host_usb_route_is_active()&&leases==0);
 assert(host_usb_route_result()==8);
 return 0;
}
"""
fixture += '\nvoid companion_session_get(companion_session_snapshot_t *s){*s=(companion_session_snapshot_t){exclusive,transport,3};}\nbool host_link_peripherals_are_idle(void){return idle;}\n'
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'esp_err.h').write_text(notice+'#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_STATE 1\n#define ESP_ERR_NOT_FINISHED 2\n')
 (p/'esp_log.h').write_text(notice+'#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGI(tag,...) ((void)(tag))\n')
 (p/'host_link.h').write_text(notice+'esp_err_t host_link_cdc_init(void);bool host_link_peripherals_are_idle(void);\n')
 (p/'led_control.h').write_text(notice+'void led_signal_info(void);void led_signal_warning(void);\n')
 (p/'power_manager.h').write_text(notice+'esp_err_t power_manager_no_sleep_acquire(void);esp_err_t power_manager_no_sleep_release(void);\n')
 (p/'tusb_desc.h').write_text(notice+'bool busb_host_owned(void);bool busb_hid_is_exposed(void);bool busb_msc_is_exposed(void);bool busb_voice_is_exposed(void);bool usb_mux_is_native(void);esp_err_t usb_mux_result(void);esp_err_t usb_mux_request_native(bool);\n')
 (p/'companion_session.h').write_text(notice+'typedef struct {bool is_exclusive;int transport;int state;} companion_session_snapshot_t;\n#define COMPANION_TRANSPORT_WEB 1\n#define COMPANION_SESSION_CONNECTED 3\nvoid companion_session_get(companion_session_snapshot_t *);\n')
 (p/'spi_protocol.h').write_text(notice+'#define SPI_ID_HOST_USB_ROUTE_SET 0x87\n#define SPI_ID_HOST_USB_ROUTE_STATUS 0x88\n#define SPI_STATUS_OK 0\n#define SPI_STATUS_INVALID_ARG 1\n#define SPI_STATUS_BUSY 2\n')
 (p/'test.c').write_text(notice+fixture)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(p),'-I'+str(source.parent/'include'),'-I'+str(root/'firmware_p4/components/Drivers/st25r3916/include'),str(source),str(p/'test.c'),'-o',str(p/'test')],check=True,timeout=60)
 subprocess.run([str(p/'test')],check=True,timeout=60)
print('USB routing pending switch, disconnect, CDC failure and previous-route restoration passed')
