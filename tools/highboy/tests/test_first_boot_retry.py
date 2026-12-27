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

import subprocess
import tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
service=ROOT/"firmware_p4/components/Service"
source=(service/"storage_api/tos_first_boot.c").read_text()
tree=source[source.index("static const char *const FIRST_BOOT_DIRS[]"):]
tree=tree[:tree.index("};")+2]
def function(signature):
    start=source.index(signature);end=source.index("{",start)+1;depth=1
    while depth:
        depth+=(source[end]=="{")-(source[end]=="}");end+=1
    return source[start:end]+"\n"
code=source.split("#include",1)[0]+r'''
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_NOT_FOUND 2
#define ESP_ERR_INVALID_STATE 3
#define PATH_CHECK_ATTEMPTS 3U
#define PATH_CHECK_DELAY_MS 300U
#define CONFIG_TEMP_PATH_SIZE 256
#include "tos_storage_paths.h"
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(tag, ...) do {if(0) printf(__VA_ARGS__);} while(0)
#define pdMS_TO_TICKS(x) (x)
''' + tree + r'''
static int root_at,assets_at,copies;
static int sequence[3],reads,delays,saves,marks,dirs,mode,save_error,led_saves;
static void led_signal_error(void) {}
static void led_signal_info(void) {}
static void vTaskDelay(unsigned ticks) {assert(ticks==300);++delays;}
static int mock_stat(const char *path,struct stat *st) {
 (void)st;int e=0;
 if(mode==0) {assert(reads<3);e=sequence[reads];}
 else if(!strcmp(path,TOS_PATH_SETUP_MARKER)) e=mode>=8 ? 0:mode==1 ? EIO:ENOENT;
 else if(!strcmp(path,TOS_PATH_CONFIG_SCREEN)) e=mode>=5 ? 0:mode==2 ? EIO:ENOENT;
 else if(mode>=5 && !strcmp(path,TOS_PATH_CONFIG_LED)) e=mode==7 ? EIO:ENOENT;
 else if(mode>=5 && !strcmp(path,TOS_PATH_CONFIG_LED ".tmp")) e=mode==6 ? 0:ENOENT;
 else if(!strcmp(path,TOS_PATH_CONFIG_SCREEN ".tmp")) e=mode==3 ? 0:ENOENT;
 ++reads;errno=e;return e ? -1:0;
}
#define stat mock_stat
static bool storage_is_mounted(void) {return true;}
static int storage_mkdir_recursive(const char *path) {
 ++dirs;
 if(!strcmp(path,TOS_PATH_RFID)){
  assert(!root_at && !strcmp(path,"/sdcard/rfid"));root_at=dirs;
  if(mode==9)return ESP_FAIL;
 }
 if(!strcmp(path,TOS_PATH_RFID_ASSETS)){
  assert(root_at && !assets_at && !strcmp(path,"/sdcard/rfid/assets"));assets_at=dirs;
  if(mode==10)return ESP_FAIL;
 }
 return ESP_OK;
}
static int tos_config_save(const char *path,const char *module) {
 if(!strcmp(path,TOS_PATH_CONFIG_LED)){assert(!strcmp(module,"led"));++led_saves;}
 else assert(!strcmp(path,TOS_PATH_CONFIG_SCREEN) && !strcmp(module,"screen"));
 ++saves;return save_error;
}
static void copy_flash_assets_to_sd(void) {++copies;}
static void migrate_themes_to_sd(void) {}
static void mark_setup_done(void) {++marks;}
'''
# Function-like macro avoids changing the struct stat type.
code=code.replace("#define stat mock_stat", "#define stat(path, st) mock_stat(path, st)")
for signature in ["static esp_err_t check_path(","static esp_err_t config_is_missing(","esp_err_t tos_first_boot_setup("]:
    code+=function(signature)
code+=r'''
static void reset(int scenario) {mode=scenario;root_at=assets_at=copies=reads=delays=saves=marks=dirs=save_error=led_saves=0;}
int main(void) {
 reset(0);sequence[0]=EIO;sequence[1]=0;
 assert(check_path("test")==ESP_OK && reads==2 && delays==1);
 reset(0);sequence[0]=sequence[1]=sequence[2]=ENOENT;
 assert(check_path("test")==ESP_ERR_NOT_FOUND && reads==3 && delays==2);
 reset(0);sequence[0]=EIO;sequence[1]=sequence[2]=ENOENT;
 assert(check_path("test")==ESP_FAIL);
 reset(0);sequence[0]=sequence[1]=sequence[2]=EACCES;
 assert(check_path("test")==ESP_FAIL);
 reset(1);assert(tos_first_boot_setup()==ESP_FAIL && !saves && !dirs && !marks);
 reset(2);assert(tos_first_boot_setup()==ESP_FAIL && !saves && !marks);
 reset(3);assert(tos_first_boot_setup()==ESP_OK && !saves && marks==1);
 reset(4);assert(tos_first_boot_setup()==ESP_OK && saves==1 && marks==1);
 assert(root_at>0 && assets_at>root_at && copies==1);
 int total_dirs=dirs;
 for(int scenario=8;scenario<=10;scenario++){
  reset(scenario);
  assert(tos_first_boot_setup()==(scenario==8?ESP_OK:ESP_FAIL));
  assert(root_at>0 && assets_at>root_at && dirs==total_dirs && reads==1);
  assert(!saves && !marks && copies==(scenario==8));
 }
 reset(5);assert(tos_first_boot_setup()==ESP_OK && led_saves==1 && saves==1 && marks==1);
 reset(6);assert(tos_first_boot_setup()==ESP_OK && !saves && marks==1);
 reset(7);assert(tos_first_boot_setup()==ESP_FAIL && !saves && !marks);
 reset(5);save_error=ESP_FAIL;assert(tos_first_boot_setup()==ESP_FAIL && led_saves==1 && !marks);
 reset(4);save_error=ESP_FAIL;
 assert(tos_first_boot_setup()==ESP_FAIL && saves==1 && !marks);
}
'''
with tempfile.TemporaryDirectory() as directory:
    p=Path(directory);(p/"test.c").write_text(code)
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-fsanitize=undefined",
                    "-I",str(service/"storage_api/include"),"-I",str(service/"storage_vfs/include"),
                    str(p/"test.c"),"-o",str(p/"test")],check=True)
    subprocess.run([str(p/"test")],check=True)
print("PASS: first-boot retries, RFID tree reconciliation with and without the marker, ENOENT-only creation, I/O refusal, temporary recovery and failed-save marker suppression")
