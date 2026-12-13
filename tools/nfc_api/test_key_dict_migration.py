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


"""Ensure incomplete SD migration retains the legacy NVS dictionary."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=root/'firmware_p4/components/Applications/nfc/protocols/mifare/mf_key_dict.c'
text=source.read_text();production=text[text.index('static void migrate_legacy_nvs'):text.index('void mf_key_dict_init')]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
#define ESP_OK 0
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define MF_KEY_SIZE 6
#define SD_USER_DIC "user.dic"
#define LEGACY_NVS_NS "nfc_dict"
#define LEGACY_NVS_KEY_COUNT "extra_count"
#define LEGACY_NVS_KEY_PREFIX "k_"
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(tag,...) do { if (0) printf(__VA_ARGS__); } while (0)
static int mode,reads,appends,erases,commits,closes;
static int nvs_open(const char *name,int access,nvs_handle_t *handle){(void)name;*handle=access;return 0;}
static int nvs_get_u8(int handle,const char *key,uint8_t *count){(void)handle;(void)key;*count=2;return 0;}
static void nvs_close(int handle){(void)handle;closes++;}
static int nvs_get_blob(int handle,const char *name,uint8_t *key,size_t *length){(void)handle;(void)name;reads++;key[0]=(uint8_t)reads;if(mode==1&&reads==2)return 1;if(mode==2&&reads==2)*length=5;return 0;}
static int nfc_dict_append_key(const char *path,const uint8_t *key,size_t length){(void)path;(void)key;assert(length==6);appends++;return mode==3&&appends==2?1:0;}
static int nvs_erase_all(int handle){(void)handle;erases++;return mode==4?1:0;}
static int nvs_commit(int handle){(void)handle;commits++;return mode==5?1:0;}
"""
main=r"""
int main(int argc,char **argv){assert(argc==2);mode=atoi(argv[1]);migrate_legacy_nvs();assert(reads==2&&closes==2);if(mode>=1&&mode<=3){assert(!erases&&!commits);}else{assert(erases==1&&commits==(mode!=4));}return 0;}
"""
with tempfile.TemporaryDirectory() as directory:
 p=Path(directory);(p/'test.c').write_text(fixture+production+main)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 for mode in range(6):subprocess.run([str(p/'test'),str(mode)],check=True)
print('Legacy dictionary migration preserves NVS on read, length and SD append failures')
