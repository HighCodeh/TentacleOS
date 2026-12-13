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

"""Test storage wire snapshot bounds and lifecycle exclusion."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/"firmware_p4/components/Service/host_link"
with tempfile.TemporaryDirectory(prefix="highboy-storage-info-") as directory:
    p=Path(directory)
    (p/"esp_log.h").write_text("#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n")
    (p/"led_control.h").write_text("void led_signal_info(void);void led_signal_warning(void);\n")
    (p/"esp_littlefs.h").write_text("#include <stddef.h>\nint esp_littlefs_info(const char *,size_t *,size_t *);\n")
    (p/"spi_protocol.h").write_text("enum {SPI_STATUS_OK,SPI_STATUS_INVALID_ARG,SPI_STATUS_UNSUPPORTED,SPI_STATUS_BUSY};\n#define SPI_ID_HOST_STORAGE_INFO 0x74\n#define SPI_ID_HOST_STORAGE_EJECT 0x7A\n#define SPI_ID_HOST_STORAGE_REMOUNT 0x7B\n")
    (p/"vfs_core.h").write_text("""
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
typedef struct {uint64_t total_bytes,used_bytes;} vfs_statvfs_t;
int vfs_statvfs(const char *,vfs_statvfs_t *);
""")
    (p/"vfs_sdcard.h").write_text("""
#include <stdbool.h>
#include <stddef.h>
int vfs_sdcard_deinit(void);
int vfs_sdcard_remount(void);
bool vfs_sdcard_try_acquire(void);
void vfs_sdcard_release(void);
bool vfs_sdcard_is_mounted(void);
bool vfs_sdcard_get_name(char *,size_t);
const char *vfs_sdcard_fs_type(void);
""")
    (p/"test.c").write_text(r"""
#include "host_link_storage.h"
#include "vfs_core.h"
#include "vfs_sdcard.h"
#include "spi_protocol.h"
#include <assert.h>
#include <string.h>
static bool busy,mounted=true,held;
static int releases,queries,error,flash_calls,flash_error,ejects,eject_error,infos,warnings,remounts;
int vfs_sdcard_remount(void){remounts++;return eject_error;}
int vfs_sdcard_deinit(void){ejects++;return eject_error;}
void led_signal_info(void){infos++;}
void led_signal_warning(void){warnings++;}
int esp_littlefs_info(const char *label,size_t *total,size_t *used){assert(strcmp(label,"assets")==0);flash_calls++;*total=3997696;*used=1699840;return flash_error;}
static uint64_t total=1000000000000ULL,used=200000000000ULL;
bool vfs_sdcard_try_acquire(void){if(busy)return false;assert(!held);held=true;return true;}
void vfs_sdcard_release(void){assert(held);held=false;releases++;}
bool vfs_sdcard_is_mounted(void){assert(held);return mounted;}
bool vfs_sdcard_get_name(char *out,size_t n){assert(held&&n>=5);strcpy(out,"CARD");return true;}
const char *vfs_sdcard_fs_type(void){assert(held);return "exFAT";}
int vfs_statvfs(const char *path,vfs_statvfs_t *out){assert(held&&strcmp(path,"/sdcard")==0);queries++;out->total_bytes=total;out->used_bytes=used;return error;}
int main(void){
 uint8_t out[59];uint16_t length;memset(out,0xAA,sizeof(out));
 assert(host_storage_handle(0x74,NULL,0,out,57,&length)==SPI_STATUS_INVALID_ARG&&!releases);
 busy=true;assert(host_storage_handle(0x74,NULL,0,out,58,&length)==SPI_STATUS_BUSY&&!releases&&!length);busy=false;
 assert(host_storage_handle(0x74,NULL,0,out,58,&length)==SPI_STATUS_OK&&length==58&&out[58]==0xAA&&releases==1);
 uint64_t decoded;memcpy(&decoded,out+6,8);assert(decoded==total);memcpy(&decoded,out+14,8);assert(decoded==used);
 assert(out[0]==1&&out[1]==1&&strcmp((char*)out+22,"CARD")==0&&strcmp((char*)out+46,"exFAT")==0);
 error=257;assert(host_storage_handle(0x74,NULL,0,out,58,&length)==SPI_STATUS_OK);
 int32_t failure;memcpy(&failure,out+2,4);assert(failure==257);memcpy(&decoded,out+6,8);assert(decoded==0);
 error=0;used=total+1;assert(host_storage_handle(0x74,NULL,0,out,58,&length)==SPI_STATUS_OK);memcpy(&failure,out+2,4);assert(failure==-1);
 mounted=false;int before=queries;assert(host_storage_handle(0x74,NULL,0,out,58,&length)==SPI_STATUS_OK&&out[1]==0&&queries==before&&!held);
 uint8_t selector=1;busy=true;before=releases;
 assert(host_storage_handle(0x74,&selector,1,out,21,&length)==SPI_STATUS_OK&&length==21&&releases==before&&flash_calls==1);
 memcpy(&decoded,out+5,8);assert(decoded==3997696);memcpy(&decoded,out+13,8);assert(decoded==1699840);
 flash_error=259;assert(host_storage_handle(0x74,&selector,1,out,21,&length)==SPI_STATUS_OK);memcpy(&failure,out+1,4);assert(failure==259);memcpy(&decoded,out+5,8);assert(decoded==0);
 assert(host_storage_handle(0x74,&selector,1,out,20,&length)==SPI_STATUS_INVALID_ARG&&length==0);
 selector=2;assert(host_storage_handle(0x74,&selector,1,out,58,&length)==SPI_STATUS_INVALID_ARG);
 assert(host_storage_handle(0x74,NULL,1,out,58,&length)==SPI_STATUS_INVALID_ARG);
 selector=1;out[4]=0xAA;
 assert(host_storage_handle(0x7A,&selector,1,out,4,&length)==SPI_STATUS_OK&&length==4&&infos==1&&out[4]==0xAA&&ejects==1);
 eject_error=259;assert(host_storage_handle(0x7A,&selector,1,out,4,&length)==SPI_STATUS_OK&&warnings==1&&infos==1);memcpy(&failure,out,4);assert(failure==259);
 assert(host_storage_handle(0x7A,&selector,1,out,3,&length)==SPI_STATUS_INVALID_ARG);
 selector=0;assert(host_storage_handle(0x7A,&selector,1,out,4,&length)==SPI_STATUS_INVALID_ARG&&ejects==2);
 assert(host_storage_handle(0x7A,NULL,0,out,4,&length)==SPI_STATUS_INVALID_ARG);
 selector=1;eject_error=0;assert(host_storage_handle(0x7B,&selector,1,out,4,&length)==SPI_STATUS_OK&&remounts==1&&ejects==2);
 eject_error=259;assert(host_storage_handle(0x7B,&selector,1,out,4,&length)==SPI_STATUS_OK);memcpy(&failure,out,4);assert(failure==259);
 return 0;
}
""")
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined","-I",str(p),"-I",str(SOURCE/"include"),str(SOURCE/"host_link_storage.c"),str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True,timeout=10)
print("Storage snapshot: bounds, capacity failures, unmounted and lease release passed.")
