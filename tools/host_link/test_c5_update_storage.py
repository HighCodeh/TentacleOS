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


"""Test the production C5 updater SD preflight and lease cleanup with fake SPI."""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/c5_flasher/c5_flasher.c").read_text()
start = source.index("esp_err_t c5_flasher_update(")
end = source.index("\nesp_err_t c5_flasher_ping", start)
production = source[start:end]
defines = "\n".join(re.findall(r"^#define .*$", source, re.M))
fixture = r"""
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 259
#define ESP_ERR_NOT_SUPPORTED 262
#define ESP_ERR_NOT_FOUND 261
#define ESP_ERR_INVALID_SIZE 260
#define ESP_ERR_INVALID_ARG 258
#define ESP_ERR_NO_MEM 257
#define ESP_ERR_TIMEOUT 263
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define pdTICKS_TO_MS(x) (x)
enum {SPI_OTA_TRANSPORT_SPI, SPI_ID_SYSTEM_OTA_BEGIN, SPI_ID_SYSTEM_OTA_DATA};
enum {SPI_OTA_STATE_ERASING, SPI_OTA_STATE_READY, SPI_OTA_STATE_RECEIVING,
 SPI_OTA_STATE_ERROR, SPI_OTA_STATE_DONE};
typedef struct {int unused;} spi_header_t;
typedef struct {uint32_t size; uint8_t transport;} spi_ota_begin_t;
typedef struct {int state; uint32_t bytes_written;} spi_ota_status_t;
static unsigned leases,releases,opens,closes,allocs,begins,guards,ends,written,total,seek_calls;
static bool allow_sd,fail_open,fail_alloc,short_read;
static int fail_seek;
static long fake_size;
static _Atomic uint32_t s_ota_sent,s_ota_total;
static bool vfs_sdcard_try_acquire(void){if(!allow_sd)return false;leases++;return true;}
static void vfs_sdcard_release(void){assert(closes==opens);releases++;}
static int spi_bridge_maintenance_begin(void){guards++;return ESP_OK;}
static void spi_bridge_maintenance_end(void){ends++;}
static void spi_bridge_recovery_disable(void){}
static void spi_bridge_set_alive(bool alive){assert(!alive);}
static void *heap_caps_malloc(size_t size,int caps){assert(size==240&&caps==3);allocs++;return fail_alloc?NULL:malloc(size);}
static FILE *test_open(const char *path,const char *mode){(void)path;assert(!strcmp(mode,"rb"));assert(leases==1);if(fail_open)return NULL;opens++;return (FILE*)1;}
static int test_seek(FILE *file,long offset,int whence){(void)file;(void)offset;(void)whence;return ++seek_calls==(unsigned)fail_seek?-1:0;}
static long test_tell(FILE *file){(void)file;return fake_size;}
static size_t test_read(void *buffer,size_t size,size_t count,FILE *file){(void)file;assert(size==1&&leases==1&&releases==0);memset(buffer,0,count);return short_read?0:count;}
static int test_close(FILE *file){(void)file;closes++;return 0;}
static int64_t esp_timer_get_time(void){static int64_t now;return now+=1000;}
static uint32_t xTaskGetTickCount(void){return 1;}
static void vTaskDelay(uint32_t ticks){(void)ticks;}
static const char *esp_err_to_name(int code){(void)code;return "fake";}
static int c5_ota_poll(spi_ota_status_t *out){out->bytes_written=written;out->state=written==total?SPI_OTA_STATE_DONE:SPI_OTA_STATE_READY;return ESP_OK;}
static int spi_bridge_send_command(int command,const uint8_t *data,uint8_t length,spi_header_t *header,void *out,size_t capacity,int timeout){
 (void)header;(void)out;(void)capacity;(void)timeout;
 if(command==SPI_ID_SYSTEM_OTA_BEGIN){begins++;total=((const spi_ota_begin_t*)data)->size;}else written+=length;
 return ESP_OK;
}
#define fopen test_open
#define fseek test_seek
#define ftell test_tell
#define fread test_read
#define fclose test_close
"""
checks = r"""
static void reset(void){leases=releases=opens=closes=allocs=begins=guards=ends=written=total=seek_calls=0;allow_sd=true;fail_open=fail_alloc=short_read=false;fail_seek=0;fake_size=481;s_ota_sent=s_ota_total=999;}
static void balanced(void){assert(leases==releases&&opens==closes&&guards==ends);}
int main(void){
 reset();allow_sd=false;assert(c5_flasher_update(NULL,0,0)==ESP_ERR_INVALID_STATE);assert(!begins&&!opens);balanced();
 reset();fail_open=true;assert(c5_flasher_update(NULL,0,0)==ESP_ERR_NOT_FOUND);assert(!begins);balanced();
 for(int seek=1;seek<=2;seek++){reset();fail_seek=seek;assert(c5_flasher_update(NULL,0,0)==ESP_FAIL);assert(!begins&&!allocs);balanced();}
 long sizes[]={0,-1,((long)UINT32_MAX)+1};
 for(unsigned i=0;i<3;i++){reset();fake_size=sizes[i];assert(c5_flasher_update(NULL,0,0)==ESP_ERR_INVALID_SIZE);assert(!begins);balanced();}
 reset();fail_alloc=true;assert(c5_flasher_update(NULL,0,0)==ESP_ERR_NO_MEM);assert(!begins&&allocs==1);balanced();
 reset();short_read=true;assert(c5_flasher_update(NULL,0,0)==ESP_FAIL);assert(begins==1);balanced();
 reset();assert(c5_flasher_update(NULL,0,0)==ESP_OK);assert(written==481&&s_ota_sent==481&&allocs==1);balanced();
 reset();uint8_t image[4]={0};assert(c5_flasher_update(image,sizeof(image),0)==ESP_OK);assert(!leases&&!opens&&!allocs&&written==4);balanced();
 puts("C5 updater SD lease, seeks, size, PSRAM failure, short read and caller-image cleanup passed");
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-c5-update-") as directory:
    path = Path(directory)
    (path / "test.c").write_text(source.split("#include", 1)[0] + fixture + "\n" + defines + "\n" + production + checks)
    subprocess.run(["cc", "-std=c11", "-fsanitize=address,undefined", "-g", str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
