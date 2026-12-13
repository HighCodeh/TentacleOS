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

"""Exercise production BadUSB admission without sending HID reports."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_badusb.c').read_text()
handler=extract(source,'static void run_mouse(void) {')+'\n'+extract(source,'static void badusb_run_task(void *arg) {')+'\n'+extract(source,'uint8_t host_badusb_handle(uint16_t cmd,')
fixture=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdatomic.h>
#include "spi_protocol.h"
#define BADUSB_MOUSE_POLL_MS 20
#define BADUSB_MOUSE_IDLE_US 60000000LL
#define BADUSB_BYTE_BITS 8
#define pdMS_TO_TICKS(ms) (ms)
static int64_t clock_us;
static unsigned moves,clicks,scrolls,keys;
static void hid_hal_press_key(uint8_t key,uint8_t modifiers){keys++;assert(key==4&&modifiers==0x88);}
static int8_t moved_x,moved_y;
static int64_t esp_timer_get_time(void){return clock_us;}
static void vTaskDelay(int ms){clock_us+=(int64_t)ms*1000;}
static void hid_hal_mouse_move(int8_t x,int8_t y){moves++;moved_x=x;moved_y=y;}
static void hid_hal_mouse_click(uint8_t buttons){clicks++;assert(buttons==1);}
static void hid_hal_mouse_scroll(int8_t wheel){scrolls++;assert(wheel==-1);}
#define BADUSB_MOUSE_PACKET_SIZE 4
#define BADUSB_MOUSE_MOVE 1
#define BADUSB_MOUSE_CLICK 2
#define BADUSB_MOUSE_SCROLL 3
#define BADUSB_KEY_PRESS 4
#define BADUSB_KEY_PACKET_SIZE 2
#define BADUSB_KEY_FIRST 4
#define BADUSB_KEY_LAST 0x73
#define BADUSB_MOUSE_BUTTON_MASK 7
#define BADUSB_MOUSE_INVALID_DELTA 0x80
static atomic_bool s_mouse_ready;
static atomic_uint_least32_t s_mouse_report;
static bool s_is_mouse;
#define BADUSB_TARGET_BLE 1
#define BADUSB_CONFIG_PREFIX_SIZE 2
#define BADUSB_ASSETS_PREFIX "/assets/"
#define BADUSB_TASK_STACK 4096
#define BADUSB_TASK_PRIORITY 5
#define BADUSB_TASK_CORE 0
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_LOGE(...) ((void)0)
#define pdPASS 1
typedef enum {DUCKY_LAYOUT_US,DUCKY_LAYOUT_ABNT2,DUCKY_LAYOUT_COUNT} ducky_layout_t;
static atomic_bool s_busy,s_abort;
static atomic_int s_last_error;
static bool s_use_ble,ble_transport,fail_task;
static ducky_layout_t s_layout;
static void *s_task;
static char s_path[160];
static unsigned starts;
static bool host_link_is_ble_transport(void){return ble_transport;}
static void host_badusb_stop(void){s_abort=true;}
#define BADUSB_CLEANUP_POLL_MS 100
#define DUCKY_OUTPUT_BLUETOOTH 1
#define DUCKY_OUTPUT_USB 0
#define ESP_LOGI(...) ((void)0)
static bool native_route;
static int init_error,route_error,route_calls,deinits,ran,deleted;
static ducky_layout_t applied_layout;
static bool badusb_should_abort(void){return s_abort;}
static void ducky_set_abort_callback(bool (*callback)(void)){}
static void ducky_set_layout(ducky_layout_t layout){applied_layout=layout;}
static void ducky_set_output_mode(int mode){}
static bool usb_mux_is_native(void){return native_route;}
static int usb_mux_set_native(bool native){route_calls++;if(native && route_error)return route_error;native_route=native;return ESP_OK;}
static int bad_ble_init(void){return init_error;}
static int bad_usb_init(void){return init_error;}
static int bad_ble_deinit(void){deinits++;return ESP_OK;}
static int bad_usb_deinit(void){deinits++;return ESP_OK;}
static bool bad_ble_wait_for_connection_ex(bool (*callback)(void)){return !callback();}
static bool bad_usb_wait_for_connection_ex(bool (*callback)(void)){assert(native_route);return !callback();}
static int run_current_path(void){ran++;return ESP_OK;}
static void vTaskDelete(void *task){deleted++;}
static void badusb_run_task(void *arg);
static int xTaskCreatePinnedToCore(void (*fn)(void*),const char *name,int size,void *arg,int priority,void **task,int core){
 assert(fn==badusb_run_task);if(fail_task)return 0;starts++;return pdPASS;
}
"""
tests=r"""
int main(void){
 uint8_t payload[180]={1,1};const char *path="/sdcard/test.txt";
 memcpy(payload+2,path,strlen(path));uint16_t len=strlen(path)+2;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_OK);
 assert(s_busy && s_use_ble && s_layout==DUCKY_LAYOUT_ABNT2 && starts==1 && !strcmp(s_path,path));
 payload[1]=0;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_BUSY);
 assert(s_layout==DUCKY_LAYOUT_ABNT2);
 s_busy=false;ble_transport=true;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_BUSY);
 ble_transport=false;payload[0]=0;fail_task=true;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_ERROR);
 assert(!s_busy && s_last_error==ESP_ERR_NO_MEM);fail_task=false;
 payload[1]=2;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 payload[1]=0;payload[0]=2;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,len,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 payload[0]=0;
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN_CONFIGURED,payload,2,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_badusb_handle(SPI_ID_BADUSB_RUN,(const uint8_t*)path,strlen(path),NULL,0,NULL)==SPI_STATUS_OK);
 assert(s_layout==DUCKY_LAYOUT_US && !s_use_ble && starts==2);
 s_busy=false;uint8_t target=0;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_START,&target,1,NULL,0,NULL)==SPI_STATUS_OK);
 assert(s_is_mouse && s_busy && !s_mouse_ready && starts==3);
 uint8_t move[]={1,12,244,0},click[]={2,1,0,0},out[1];uint16_t size;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_STATUS,NULL,0,out,1,&size)==SPI_STATUS_OK && out[0]==1);
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,move,4,NULL,0,NULL)==SPI_STATUS_BUSY);
 s_mouse_ready=true;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_STATUS,NULL,0,out,1,&size)==SPI_STATUS_OK && out[0]==2);
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,move,4,NULL,0,NULL)==SPI_STATUS_OK);
 uint32_t report=s_mouse_report;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,click,4,NULL,0,NULL)==SPI_STATUS_BUSY && s_mouse_report==report);
 s_mouse_report=0;click[1]=8;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,click,4,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 move[1]=128;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,move,4,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 move[1]=0;s_abort=true;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_INPUT,move,4,NULL,0,NULL)==SPI_STATUS_BUSY);
 s_busy=false;
 assert(host_badusb_handle(SPI_ID_BADUSB_MOUSE_STATUS,NULL,0,out,1,&size)==SPI_STATUS_OK && out[0]==0);
 s_abort=false;s_mouse_report=2|(1<<8);run_mouse();
 assert(clicks==1 && moves==1 && !moved_x && !moved_y && s_abort && !s_mouse_ready && !s_mouse_report);
 assert(clock_us>=BADUSB_MOUSE_IDLE_US);
 s_abort=false;s_mouse_report=3|(255<<8);run_mouse();assert(scrolls==1);
 s_busy=true;s_is_mouse=true;s_mouse_ready=true;s_abort=false;s_mouse_report=0;
 const uint8_t key[]={4,0x88},bad_key[]={2,0},last_key[]={0x74,0};
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,key,2,NULL,0,NULL)==SPI_STATUS_OK);
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,key,2,NULL,0,NULL)==SPI_STATUS_BUSY);
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,bad_key,2,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,last_key,2,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,key,1,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 run_mouse();assert(keys==1);
 s_is_mouse=false;s_mouse_ready=true;
 assert(host_badusb_handle(SPI_ID_BADUSB_KEY_INPUT,key,2,NULL,0,NULL)==SPI_STATUS_BUSY);

 s_abort=true;s_mouse_report=1|(12<<8);run_mouse();assert(!s_mouse_report && !s_mouse_ready && moves==4);
 s_is_mouse=false;s_use_ble=false;s_abort=false;s_busy=true;s_layout=DUCKY_LAYOUT_ABNT2;
 badusb_run_task(NULL);assert(applied_layout==DUCKY_LAYOUT_ABNT2 && ran==1 && deinits==1 && !native_route && route_calls==2 && !s_busy);
 route_error=0x107;s_busy=true;badusb_run_task(NULL);assert(ran==1 && deinits==2 && !native_route && s_last_error==0x107);
 route_error=0;init_error=0x101;s_busy=true;int prior_routes=route_calls;badusb_run_task(NULL);assert(route_calls==prior_routes && deinits==2 && !s_busy);
 init_error=0;native_route=true;s_busy=true;badusb_run_task(NULL);assert(native_route && ran==2);
 s_use_ble=true;s_busy=true;prior_routes=route_calls;badusb_run_task(NULL);assert(route_calls==prior_routes && ran==3 && deleted==5);



}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory)
 (p/'esp_rom_crc.h').write_text('#include <stdint.h>\nstatic inline uint16_t esp_rom_crc16_le(uint16_t c,const void *p,unsigned n){return c;}\n')
 (p/'test.c').write_text(fixture+handler+tests)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-I'+str(p),'-I'+str(ROOT/'firmware_p4/components/Service/spi_bridge/include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('BadUSB per-run layout, transport ownership and task-failure tests passed')
