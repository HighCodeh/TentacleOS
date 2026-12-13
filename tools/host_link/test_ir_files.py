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

"""Exercise the IR file adapter bounds, roots, memory and ownership."""
import re
import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_ir_files.c').read_text()
source=re.sub(r'^#include.*$', '', source, flags=re.M)
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
typedef int esp_err_t;
#define ESP_OK 0
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_ID_IR_FILE_OPEN 0x20
#define SPI_ID_IR_FILE_LIST 0x21
#define SPI_ID_IR_FILE_SEND 0x22
#define SPI_ID_IR_FILE_CLOSE 0x23
#define SPI_ID_IR_FILE_RENAME 0x25
#define IR_STORE_NAME_MAX 32
#define IR_FILE_CONTENT_MAX 524288
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGW(...) ((void)TAG)
#define ESP_LOGI(...) ((void)TAG)
#define ESP_LOGE(...) ((void)TAG)
typedef struct {char name[32];bool is_raw;uint32_t frequency;struct{int protocol;uint32_t address,command;}data;} ir_signal_t;
typedef struct{ir_signal_t *signals;size_t count;}ir_file_t;
static bool alloc_fail,parse_fail,active;
static int tx_error,close_error,init_error,rename_error,renames;
static int ir_store_rename(const char *old,const char *next){assert(!strcmp(old,"old")&&!strcmp(next,"new"));renames++;return rename_error;}
static unsigned sends,closes;
static FILE *mock_open(const char *path,const char *mode){(void)path;(void)mode;FILE *f=tmpfile();assert(f);fputs("test library",f);rewind(f);return f;}
#define fopen mock_open
static void *heap_caps_malloc(size_t size,int caps){assert(caps==3);return alloc_fail?NULL:malloc(size);}
static void ir_file_free(ir_file_t *file){free(file->signals);memset(file,0,sizeof(*file));}
static int ir_file_parse(const char *text,ir_file_t *file){assert(strcmp(text,"test library")==0);file->count=40;file->signals=calloc(40,sizeof(ir_signal_t));assert(file->signals);for(int i=0;i<40;i++){strcpy(file->signals[i].name,"Power");file->signals[i].data.protocol=2;file->signals[i].frequency=38000;}return parse_fail?1:0;}
static int ir_file_send(const ir_signal_t *signal){assert(signal);sends++;return tx_error;}
static int ir_tx_init(void){return init_error;}
static int host_ir_close_tx(void){closes++;return close_error;}
static bool host_ir_is_active(void){return active;}
static void led_signal_info(void){}
static void led_signal_warning(void){}
static const char *esp_err_to_name(int error){(void)error;return "mock";}
"""
# Keep mocked diagnostic function referenced even when logs are elided.
fixture=fixture.replace('#define ESP_LOGW(...) ((void)TAG)', '#define ESP_LOGW(...) ((void)TAG,(void)esp_err_to_name)')
test=r"""
int main(void){
 uint8_t out[3072],index[2]={32,0};uint16_t length;
 const uint8_t path[]="/sdcard/ir/remote.ir";
 assert(host_ir_files_handle(0x20,path,sizeof(path)-1,out,sizeof(out),&length)==0);
 assert(length==2&&out[0]==40);
 const uint8_t built_in[]="/assets/ir/tv.ir";
 assert(host_ir_files_handle(0x20,built_in,sizeof(built_in)-1,out,sizeof(out),&length)==0);
 const char *rejected[]={"/assets/irfake/tv.ir","/assets/config/private.ir","/assets/ir/../bad.ir","/assets/ir/remote.bin","/assets/ir/"};
 for(unsigned i=0;i<sizeof(rejected)/sizeof(rejected[0]);i++)assert(host_ir_files_handle(0x20,(const uint8_t*)rejected[i],strlen(rejected[i]),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);

 assert(host_ir_files_handle(0x21,index,2,out,sizeof(out),&length)==0);
 assert(out[0]==40&&out[2]==8&&out[3]==32&&out[6]==2);
 active=true;assert(host_ir_files_handle(0x22,index,2,out,sizeof(out),&length)==SPI_STATUS_BUSY);assert(sends==0);
 active=false;assert(host_ir_files_handle(0x22,index,2,out,sizeof(out),&length)==0);assert(sends==1&&closes==1);
 close_error=1;assert(host_ir_files_handle(0x22,index,2,out,sizeof(out),&length)==SPI_STATUS_ERROR);
 init_error=1;assert(host_ir_files_handle(0x22,index,2,out,sizeof(out),&length)==SPI_STATUS_ERROR);assert(sends==2&&closes==3);
 index[0]=40;assert(host_ir_files_handle(0x22,index,2,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_ir_files_handle(0x20,(const uint8_t*)"/sdcard/ir/../bad.ir",19,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_ir_files_handle(0x20,path,sizeof(path),out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_ir_files_handle(0x20,path,sizeof(path)-1,out,1,&length)==SPI_STATUS_ERROR);
 alloc_fail=true;assert(host_ir_files_handle(0x20,path,sizeof(path)-1,out,sizeof(out),&length)==SPI_STATUS_ERROR);assert(s_file.count==0&&s_file.signals==NULL);
 alloc_fail=false;parse_fail=true;assert(host_ir_files_handle(0x20,path,sizeof(path)-1,out,sizeof(out),&length)==SPI_STATUS_ERROR);assert(s_file.count==0&&s_file.signals==NULL);
 assert(host_ir_files_handle(0x23,NULL,0,out,sizeof(out),&length)==0);host_ir_files_close();
 uint8_t rename_data[]={3,3,'o','l','d','n','e','w'};
 active=true;assert(host_ir_files_handle(0x25,rename_data,8,out,sizeof(out),&length)==SPI_STATUS_BUSY&&renames==0);active=false;
 for(int len=0;len<8;len++)assert(host_ir_files_handle(0x25,rename_data,len,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 assert(host_ir_files_handle(0x25,rename_data,8,out,sizeof(out),&length)==SPI_STATUS_OK&&renames==1);
 rename_error=1;assert(host_ir_files_handle(0x25,rename_data,8,out,sizeof(out),&length)==SPI_STATUS_ERROR&&renames==2);
 rename_data[3]=0;assert(host_ir_files_handle(0x25,rename_data,8,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 puts("IR library bounds, PSRAM failure, TX ownership and cleanup passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+source+test)
 subprocess.run(['cc','-std=c11','-D_DARWIN_C_SOURCE','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
