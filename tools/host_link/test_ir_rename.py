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

"""Exercise the shared native IR rename algorithm under storage failures."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_p4/components/Service/ir/ir_store.c').read_text()
functions='\n'.join(extract(source,sig) for sig in ['static bool valid_name(const char *name) {','static void path_for(const char *name, char *out, size_t cap) {','esp_err_t ir_store_rename(const char *old_name, const char *new_name) {'])
fixture=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_NOT_FOUND 3
#define ESP_ERR_INVALID_STATE 4
#define IR_STORE_NAME_MAX 32
#define IR_STORE_PATH_MAX 128
#define IR_DIR "/sdcard/ir"
#define ESP_LOGE(...) ((void)0)
typedef struct {char name[32];}ir_signal_t;
typedef struct {size_t count;ir_signal_t *signals;}ir_file_t;
static bool old_exists,new_exists,load_fail,write_fail,remove_fail,rename_fail;
static size_t count;
static unsigned loads,writes,frees,renames;
static bool ir_store_exists(const char *name){return !strcmp(name,"old")?old_exists:new_exists;}
static void ir_file_init(ir_file_t *file){memset(file,0,sizeof(*file));}
static int ir_store_load(const char *path,ir_file_t *file){assert(!strcmp(path,"/sdcard/ir/old.ir"));loads++;if(load_fail)return ESP_FAIL;file->count=count;file->signals=calloc(count,sizeof(ir_signal_t));assert(file->signals);strcpy(file->signals[0].name,"Power");return ESP_OK;}
static void ir_file_free(ir_file_t *file){free(file->signals);frees++;}
static int write_file(const ir_file_t *file,const char *name){writes++;assert(!strcmp(name,"new")&&!strcmp(file->signals[0].name,"new"));if(write_fail)return ESP_FAIL;new_exists=true;return ESP_OK;}
static int mock_remove(const char *path){if(!strcmp(path,"/sdcard/ir/old.ir")){if(remove_fail)return -1;old_exists=false;}else{assert(!strcmp(path,"/sdcard/ir/new.ir"));new_exists=false;}return 0;}
static int mock_rename(const char *old,const char *next){assert(!strcmp(old,"/sdcard/ir/old.ir")&&!strcmp(next,"/sdcard/ir/new.ir"));renames++;if(rename_fail)return -1;old_exists=false;new_exists=true;return 0;}
#define remove mock_remove
#define rename mock_rename
/* PRODUCTION */
static void reset(void){old_exists=true;new_exists=load_fail=write_fail=remove_fail=rename_fail=false;count=1;loads=writes=frees=renames=0;}
int main(void){
 reset();assert(ir_store_rename("old","new")==ESP_OK&&!old_exists&&new_exists&&writes==1&&frees==1);
 reset();count=2;assert(ir_store_rename("old","new")==ESP_OK&&!old_exists&&new_exists&&writes==0&&renames==1);
 reset();remove_fail=true;assert(ir_store_rename("old","new")==ESP_FAIL&&old_exists&&!new_exists&&frees==1);
 reset();write_fail=true;assert(ir_store_rename("old","new")==ESP_FAIL&&old_exists&&!new_exists&&frees==1);
 reset();load_fail=true;assert(ir_store_rename("old","new")==ESP_FAIL&&old_exists&&!new_exists&&writes==0);
 reset();count=2;rename_fail=true;assert(ir_store_rename("old","new")==ESP_FAIL&&old_exists&&!new_exists&&writes==0);
 reset();new_exists=true;assert(ir_store_rename("old","new")==ESP_ERR_INVALID_STATE&&loads==0);
 reset();assert(ir_store_rename("old","old")==ESP_OK&&loads==0);
 reset();old_exists=false;assert(ir_store_rename("old","new")==ESP_ERR_NOT_FOUND&&loads==0);
 const char *bad[]={"","../new",".hidden"," new","new.","new ","new/path","new\nline","01234567890123456789012345678901"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){reset();assert(ir_store_rename("old",bad[i])==ESP_ERR_INVALID_ARG&&loads==0);}
 puts("IR rename preserves originals on failure, rejects collisions and retains remote button names");
}
'''
with tempfile.TemporaryDirectory(prefix='highboy-ir-rename-') as tmp:
 path=Path(tmp);(path/'test.c').write_text(fixture.replace('/* PRODUCTION */',functions))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True,timeout=20)
