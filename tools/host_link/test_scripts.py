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

"""Exercise actual Lua/JS Companion adapter bounds, consent and ownership."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_scripts.c').read_text()
source=re.sub(r'^#include.*$', '', source, flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 0x103
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_STATUS_UNSUPPORTED 4
#define SPI_ID_HOST_SCRIPT_START 0x5d
#define SPI_ID_HOST_SCRIPT_STATUS 0x5e
#define SPI_ID_HOST_SCRIPT_STOP 0x5f
#define SPI_ID_HOST_SCRIPT_AUTHORIZE 0x60
#define SCRIPT_RUNNER_NAME_MAX 64
#define TOS_CAP_UI 32
#define EXT_RAM_BSS_ATTR
#define ESP_LOGW(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
typedef struct { bool is_running,is_waiting_consent;uint32_t generation,requested_caps;int result;char name[64],output[4096],error[192];} script_runner_snapshot_t;
static script_runner_snapshot_t current;
static unsigned starts,stops,authorizations;
static esp_err_t start_error;
static esp_err_t script_runner_start_remote(const char *name){starts++;if(start_error)return start_error;current.is_running=true;current.generation++;strcpy(current.name,name);return ESP_OK;}
static void script_runner_snapshot(script_runner_snapshot_t *out){*out=current;}
static bool script_runner_generation_is_running(uint32_t gen){return gen!=0&&gen==current.generation&&current.is_running;}
static void script_runner_stop_generation(uint32_t gen){if(gen!=0&&gen==current.generation){stops++;current.is_running=false;}}
static esp_err_t script_runner_authorize(uint32_t gen,bool allow){(void)allow;assert(gen==current.generation);authorizations++;return ESP_OK;}
"""
test=r"""
int main(void){
 uint8_t out[3072], auth[5]={1,0,0,0,1};uint16_t length;
 current.is_running=true;current.generation=7;
 assert(!host_scripts_is_active());host_scripts_stop();assert(stops==0);
 current.is_running=false;current.generation=0;
 assert(host_scripts_handle(0x5d,(const uint8_t*)"test.lua",8,out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(starts==1&&host_scripts_is_active());
 current.is_waiting_consent=true;current.requested_caps=32;
 assert(host_scripts_handle(0x60,auth,sizeof(auth),out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(authorizations==1);auth[4]=0;
 assert(host_scripts_handle(0x60,auth,sizeof(auth),out,sizeof(out),&length)==SPI_STATUS_OK);
 current.requested_caps=8;auth[4]=1;auth[0]=2;
 assert(host_scripts_handle(0x60,auth,sizeof(auth),out,sizeof(out),&length)==SPI_STATUS_BUSY);
 auth[0]=1;
 assert(host_scripts_handle(0x60,auth,sizeof(auth),out,sizeof(out),&length)==SPI_STATUS_OK);
 memset(current.output,'x',sizeof(current.output)-1);
 memset(current.error,'e',sizeof(current.error)-1);
 assert(host_scripts_handle(0x5e,NULL,0,out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(length==16+8+191+2800&&out[15]==1);
 assert(host_scripts_handle(0x5e,NULL,0,out,16,&length)==SPI_STATUS_ERROR);
 assert(host_scripts_handle(0x5d,NULL,1,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_scripts_handle(0x5d,(const uint8_t*)"bad\0.lua",8,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_scripts_handle(0x5f,NULL,0,out,sizeof(out),&length)==SPI_STATUS_OK);
 assert(stops==1&&!host_scripts_is_active());
 current.is_running=true;current.generation=2;host_scripts_stop();assert(stops==1);
 puts("Remote script consent, generation ownership and bounded output passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+source+test)
 subprocess.run(['cc','-std=c11','-D_DARWIN_C_SOURCE','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
