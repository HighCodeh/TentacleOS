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

"""Exercise production Host Link GATT/tracker ownership and stop retries."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link.c").read_text()
def extract(signature):
    start = source.index(signature + " {")
    return source[start:source.index("\n}", start) + 2]

fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_TIMEOUT 1
#define ESP_ERR_INVALID_RESPONSE 2
#define ESP_ERR_INVALID_STATE 3
#define SPI_ID_BT_TRACKER_START 0x025c
#define SPI_ID_BT_TRACKER_STOP 0x025d
#define SPI_ID_BT_APP_GATT_EXP 0x0266
#define SPI_ID_BT_GATT_STATUS 0x0276
#define SPI_ID_BT_GATT_STOP 0x0279
#define SPI_MAX_PAYLOAD 255
#define SPI_ID_WIFI_REGION_SET 0x0169
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
static unsigned region_calls, region_info, region_warnings;
static int region_error;
static void led_signal_info(void){++region_info;}
static void led_signal_warning(void){++region_warnings;}
#define SPI_STATUS_BUSY 3
#define SPI_CMD(c,o) (((c)<<8)|(o))
#define SPI_GATT_IDLE 0
#define SPI_GATT_ERROR 6
#define SPI_GATT_READY 3
#define SPI_GATT_STOPPING 5
typedef struct {uint8_t length;} spi_header_t;
typedef struct __attribute__((packed)) {uint8_t state,count,truncated;uint16_t error,handle;uint8_t length,value[64];} spi_gatt_status_t;
static atomic_bool s_has_gatt_session, s_has_tracker_session;
static bool s_is_gatt_stopping;
static int start_error, stop_error, status_error, stop_calls, start_calls, sent_status;
static uint8_t remote_state, response_length=72;
static int spi_bridge_get_timeout(int id) {(void)id;return 100;}
static int spi_bridge_send_command(int id,const void *data,int length,spi_header_t *header,uint8_t *out,size_t cap,int timeout) {
 (void)data;(void)length;(void)timeout;
 if(id==SPI_ID_WIFI_REGION_SET){++region_calls;return region_error;}
 if(id==SPI_ID_BT_APP_GATT_EXP||id==SPI_ID_BT_TRACKER_START){start_calls++;return start_error;}
 if(id==SPI_ID_BT_GATT_STOP||id==SPI_ID_BT_TRACKER_STOP){stop_calls++;return stop_error;}
 assert(id==SPI_ID_BT_GATT_STATUS);assert(cap>=72);
 memset(out,0,72);out[0]=remote_state;header->length=response_length;return status_error;
}
static uint8_t status_from_err(int error){return error;}
static void send_resp(int cat,int op,int status,const void *out,int length){(void)cat;(void)op;(void)out;(void)length;sent_status=status;}
static void observe_gatt_status(const uint8_t *data,uint8_t length);
"""
tests = r"""
int main(void) {
 dispatch_cmd(1,0x69,(const uint8_t *)"BR",2);assert(region_calls==1&&region_info==1&&!region_warnings&&sent_status==0);
 region_error=ESP_ERR_TIMEOUT;dispatch_cmd(1,0x69,(const uint8_t *)"BR",2);
 assert(region_calls==2&&region_info==1&&region_warnings==1&&sent_status==ESP_ERR_TIMEOUT);
 stop_tracker_session();assert(stop_calls==0);
 start_error=ESP_ERR_TIMEOUT;dispatch_cmd(2,0x5c,NULL,0);assert(s_has_tracker_session&&start_calls==1);
 dispatch_cmd(2,0x5c,NULL,0);assert(sent_status==SPI_STATUS_BUSY&&start_calls==1);
 stop_error=1;stop_tracker_session();assert(s_has_tracker_session&&stop_calls==1);
 stop_error=0;stop_tracker_session();assert(!s_has_tracker_session&&stop_calls==2);
 start_error=ESP_ERR_INVALID_STATE;dispatch_cmd(2,0x5c,NULL,0);assert(!s_has_tracker_session);
 start_error=0;dispatch_cmd(2,0x5c,NULL,0);assert(s_has_tracker_session);
 stop_error=1;dispatch_cmd(2,0x5d,NULL,0);assert(s_has_tracker_session);
 stop_error=0;dispatch_cmd(2,0x5d,NULL,0);assert(!s_has_tracker_session);
 start_calls=stop_calls=0;

 stop_gatt_session();assert(stop_calls==0);
 dispatch_cmd(2,0x66,NULL,0);assert(s_has_gatt_session&&start_calls==1);
 dispatch_cmd(2,0x66,NULL,0);assert(sent_status==SPI_STATUS_BUSY&&start_calls==1);
 remote_state=SPI_GATT_STOPPING;stop_gatt_session();assert(s_has_gatt_session&&s_is_gatt_stopping);
 stop_error=1;stop_gatt_session();assert(s_has_gatt_session);
 stop_error=0;status_error=1;remote_state=SPI_GATT_IDLE;stop_gatt_session();assert(s_has_gatt_session);
 status_error=0;response_length=1;stop_gatt_session();assert(s_has_gatt_session);
 response_length=72;stop_gatt_session();assert(!s_has_gatt_session&&!s_is_gatt_stopping);
 start_error=ESP_ERR_TIMEOUT;dispatch_cmd(2,0x66,NULL,0);assert(s_has_gatt_session&&s_is_gatt_stopping);
 stop_gatt_session();assert(!s_has_gatt_session);
 start_error=ESP_ERR_INVALID_STATE;dispatch_cmd(2,0x66,NULL,0);assert(!s_has_gatt_session);
 start_error=0;dispatch_cmd(2,0x66,NULL,0);remote_state=SPI_GATT_READY;
 dispatch_cmd(2,0x76,NULL,0);assert(s_has_gatt_session);
 dispatch_cmd(2,0x79,NULL,0);assert(s_has_gatt_session&&s_is_gatt_stopping);
 remote_state=SPI_GATT_ERROR;stop_gatt_session();assert(!s_has_gatt_session);
}
"""
with tempfile.TemporaryDirectory() as directory:
    root=Path(directory)
    code=fixture+extract("static void observe_gatt_status(const uint8_t *data, uint8_t length)")
    code+=extract("static void stop_gatt_session(void)")
    code+=extract("static void stop_tracker_session(void)")
    code+=extract("static void dispatch_cmd(uint8_t category, uint8_t op, const uint8_t *payload, uint8_t plen)")+tests
    (root/"test.c").write_text("/*\n"+source.split("#include")[0]+"*/\n"+code)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(root/"test.c"),"-o",str(root/"test")],check=True)
    subprocess.run([str(root/"test")],check=True)
print("Host Link GATT/tracker ownership, lost acknowledgement and stop retries passed")
