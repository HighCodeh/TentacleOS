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

"""Exercise production asynchronous SD test admission and cleanup with task fakes."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-sd-worker-") as directory:
    p=Path(directory);(p/"freertos").mkdir()
    (p/"esp_log.h").write_text("#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (p/"esp_heap_caps.h").write_text("#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n")
    (p/"led_control.h").write_text("void led_signal_info(void);void led_signal_warning(void);void led_signal_error(void);\n")
    (p/"sys_prio.h").write_text("#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n")
    (p/"freertos/FreeRTOS.h").write_text("#define pdPASS 1\n")
    (p/"freertos/task.h").write_text("int xTaskCreatePinnedToCoreWithCaps(void(*)(void*),const char*,unsigned,void*,unsigned,void*,int,unsigned);void vTaskDeleteWithCaps(void*);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY,SPI_STATUS_ERROR};\nenum {SPI_ID_HOST_STORAGE_TEST_START=0x75,SPI_ID_HOST_STORAGE_TEST_STATUS,SPI_ID_HOST_STORAGE_TEST_STOP};\n")
    (p/"vfs_sdcard.h").write_text("""
#include <stdbool.h>
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
bool vfs_sdcard_try_acquire(void);bool vfs_sdcard_is_mounted(void);void vfs_sdcard_release(void);
int vfs_sdcard_benchmark_progress(float*,float*,bool(*)(uint8_t,void*),void*);
const char *esp_err_to_name(int);
""")
    (p/"test.c").write_text(r"""
#include "host_link_storage_test.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static bool busy,held,mounted=true,task_fail;
static int releases,deleted,infos,warnings;
static void (*task)(void*);
bool vfs_sdcard_try_acquire(void){if(busy)return false;assert(!held);held=true;return true;}
bool vfs_sdcard_is_mounted(void){assert(held);return mounted;}
void vfs_sdcard_release(void){assert(held);held=false;releases++;}
int xTaskCreatePinnedToCoreWithCaps(void(*fn)(void*),const char*n,unsigned size,void*arg,unsigned priority,void*out,int core,unsigned caps){assert(held&&size==6144&&caps==3&&core==0);if(task_fail)return 0;task=fn;return 1;}
void vTaskDeleteWithCaps(void *p){deleted++;}
void led_signal_info(void){infos++;}
void led_signal_warning(void){warnings++;}
void led_signal_error(void){}
const char *esp_err_to_name(int e){return "fake";}
int vfs_sdcard_benchmark_progress(float *r,float *w,bool(*cb)(uint8_t,void*),void*c){assert(held);if(!cb(50,c))return 259;*r=8.5f;*w=3.0f;cb(100,c);return 0;}
int main(void){
 uint8_t out[16];uint16_t len;uint32_t ticket;
 busy=true;assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==SPI_STATUS_BUSY&&!host_storage_test_is_active());busy=false;
 mounted=false;assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==SPI_STATUS_ERROR&&!held);mounted=true;
 task_fail=true;assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==SPI_STATUS_ERROR&&!held&&!host_storage_test_is_active());task_fail=false;
 assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==0&&len==4&&held);memcpy(&ticket,out,4);
 assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==SPI_STATUS_BUSY);
 uint32_t stale=ticket+1;assert(host_storage_test_handle(0x76,(void*)&stale,4,out,15,&len)==SPI_STATUS_INVALID_ARG);
 assert(host_storage_test_handle(0x76,(void*)&ticket,4,out,14,&len)==SPI_STATUS_INVALID_ARG);
 task(NULL);assert(!held&&!host_storage_test_is_active()&&deleted==1&&infos==1);
 out[15]=0xAA;assert(host_storage_test_handle(0x76,(void*)&ticket,4,out,15,&len)==0&&len==15&&out[15]==0xAA&&out[0]==0&&out[1]==100);
 float rate;memcpy(&rate,out+7,4);assert(rate==8.5f);
 assert(host_storage_test_handle(0x75,NULL,0,out,4,&len)==0);memcpy(&ticket,out,4);
 assert(host_storage_test_handle(0x77,NULL,0,out,15,&len)==0&&out[0]&&out[2]);
 task(NULL);assert(!held&&!host_storage_test_is_active()&&deleted==2&&!warnings);
 return 0;
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SRC/"include"),str(SRC/"host_link_storage_test.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("SD test worker: contention, task failure, stale tickets, cancellation and cleanup passed.")
