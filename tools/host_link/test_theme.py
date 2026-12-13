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

"""Exercise the production theme command queue and checked persistence."""
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/"firmware_p4/components/Service/host_link/host_link_theme.c").read_text()
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
typedef int esp_err_t;
typedef int lv_result_t;
#define ESP_OK 0
#define LV_RESULT_OK 0
#define SPI_ID_SYSTEM_SET_THEME 0x4c
#define SPI_ID_SYSTEM_THEME_STATUS 0x64
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_STATUS_UNSUPPORTED 4
#define TOS_PATH_CONFIG_SCREEN "screen"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
static struct {char theme[32];} g_config_screen;
static bool acquire_ok=true;
static int schedule_result,load_result,save_result,saves,relayouts,infos,errors;
static char loaded[32];
static void (*callback)(void*);
static const char *esp_err_to_name(int e){(void)e;return "error";}
static void led_signal_info(void){infos++;}
static void led_signal_error(void){errors++;}
static bool ui_acquire(void){return acquire_ok;}
static void ui_release(void){}
static int lv_async_call(void (*cb)(void*),void *arg){(void)arg;if(!schedule_result)callback=cb;return schedule_result;}
static int ui_theme_load_from_name(const char *name){strcpy(loaded,name);return load_result;}
static int tos_config_save(const char *path,const char *module){(void)path;(void)module;saves++;return save_result;}
static void ui_relayout_current_screen(void){relayouts++;}
"""
tests=r"""
static uint8_t response[8];static uint16_t response_len;
static int send_name(const char *name){return host_theme_handle(0x4c,(const uint8_t*)name,strlen(name),response,sizeof(response),&response_len);}
static int status(uint32_t ticket){return host_theme_handle(0x64,(uint8_t*)&ticket,4,response,sizeof(response),&response_len);}
int main(void){
 strcpy(g_config_screen.theme,"original");
 assert(send_name("default")==SPI_STATUS_OK);assert(saves==0&&!strcmp(g_config_screen.theme,"original"));
 uint32_t ticket;memcpy(&ticket,response,4);assert(ticket!=0);assert(status(ticket)==0&&response_len==5&&response[0]==1);
 assert(send_name("cyber_blue")==SPI_STATUS_BUSY);callback(NULL);
 assert(!strcmp(loaded,"default")&&!strcmp(g_config_screen.theme,"default")&&saves==1&&infos==1);
 assert(status(ticket)==0&&response[0]==0&&response[1]==0);
 acquire_ok=false;assert(send_name("cyber_blue")==SPI_STATUS_BUSY);assert(!s_is_pending);acquire_ok=true;
 schedule_result=1;assert(send_name("cyber_blue")==SPI_STATUS_ERROR);assert(!s_is_pending);schedule_result=0;
 load_result=1;assert(send_name("cyber_blue")==0);callback(NULL);assert(saves==1&&errors==1&&!strcmp(g_config_screen.theme,"default"));
 load_result=0;save_result=1;assert(send_name("cyber_blue")==0);callback(NULL);assert(saves==2&&errors==2&&infos==1&&relayouts==2);
 for(const char **name=(const char*[]){"", "../bad","dir/name","dir\\name",".hidden",NULL};*name;name++)assert(send_name(*name)==SPI_STATUS_INVALID_ARG);
 const uint8_t invalid[]={'a',0,'b'};assert(host_theme_handle(0x4c,invalid,3,NULL,0,NULL)==SPI_STATUS_INVALID_ARG);
 assert(status(s_ticket)==0&&response[0]==0&&response[1]==1);
 assert(status(ticket)==SPI_STATUS_INVALID_ARG);
 assert(status(0)==SPI_STATUS_INVALID_ARG);
 (void)esp_err_to_name(0);
}
"""
with tempfile.TemporaryDirectory() as directory:
 root=Path(directory)
 body=source[source.index("#define THEME_NAME_MAX"):]
 (root/"test.c").write_text(source.split('#include')[0]+fixture+body+tests)
 subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(root/"test.c"),"-o",str(root/"test")],check=True)
 subprocess.run([str(root/"test")],check=True)
print("Theme queue ownership and persistence tests passed")
