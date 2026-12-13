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


"""Test Plus and NFC-V session copies and retry after failed persistence."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/'firmware_p4/components/Applications/nfc/nfc_protocol_service.c'
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_SIZE 3
#define NFC_ARCHIVE_PATH_SIZE 256
#define PROFILE_COPY_SUFFIX_BYTES 32
#define PROFILE_COPY_NAME_BYTES 110
#define UTF8_CONTINUATION_MASK 0xC0U
#define UTF8_CONTINUATION_TAG 0x80U
#define PROFILE_COPY_LIMIT 3
#define ESP_LOGI(...) ((void)0)
#define strlcpy(out,text,size) snprintf(out,size,"%s",text)
typedef struct {char heading[32];} nfc_protocol_result_t;
static char s_plus_load_path[NFC_ARCHIVE_PATH_SIZE];
static bool s_v_result_valid;
static char s_v_load_path[192];
static int s_v_card;
static bool s_plus_result_valid,active,cancelled,fail_save,fail_close;
static int s_plus_card,notifications,writes,leases;
static bool storage_ready=true;
static bool vfs_sdcard_try_acquire(void){if(!storage_ready)return false;++leases;return true;}
static void vfs_sdcard_release(void){assert(leases==1);--leases;}
static char last_saved[320];
static bool nfc_listener_is_active(void){return active;}
static bool cancel_requested(void){return cancelled;}
static void led_signal_info(void){++notifications;}
static void add_line(nfc_protocol_result_t *result,const char *text,...){(void)result;(void)text;}
static int nfc_plus_file_save(const char *path,const int *card){
 assert(leases==1);snprintf(last_saved,sizeof(last_saved),"%s",path);assert(card==&s_plus_card);assert(strcmp(path,s_plus_load_path));++writes;
 FILE *file=fopen(path,"w");assert(file);fputs("session",file);assert(fclose(file)==0);return fail_save?ESP_FAIL:ESP_OK;
}
static int checked_close(int fd){int error=close(fd);return fail_close?-1:error;}
#define close checked_close
static int nfc_v_file_save(const char *path,const int *card){
 assert(leases==1);assert(card==&s_v_card);assert(strcmp(path,s_v_load_path));++writes;
 snprintf(last_saved,sizeof(last_saved),"%s",path);
 FILE *file=fopen(path,"w");assert(file);fputs("v-session",file);assert(fclose(file)==0);
 return fail_save?ESP_FAIL:ESP_OK;
}
/* PRODUCTION */
#undef close
static void check(const char *path,const char *expected){FILE *f=fopen(path,"r");assert(f);char data[32]={0};fread(data,1,sizeof(data)-1,f);assert(fclose(f)==0);assert(strcmp(data,expected)==0);}
int main(int argc,char **argv){
 assert(argc==2);assert(snprintf(s_plus_load_path,sizeof(s_plus_load_path),"%s/card.nfc",argv[1])<(int)sizeof(s_plus_load_path));
 FILE *original=fopen(s_plus_load_path,"w");assert(original);fputs("original",original);assert(fclose(original)==0);
 char copy[320],existing[320];snprintf(existing,sizeof(existing),"%s.session-0.nfc",s_plus_load_path);
 FILE *first=fopen(existing,"w");assert(first);fputs("existing",first);assert(fclose(first)==0);
 snprintf(copy,sizeof(copy),"%s.session-1.nfc",s_plus_load_path);nfc_protocol_result_t result={0};
 assert(save_plus(&result)==ESP_ERR_INVALID_STATE);
 s_plus_result_valid=true;active=true;assert(save_plus(&result)==ESP_ERR_INVALID_STATE);active=false;
 cancelled=true;assert(save_plus(&result)==ESP_ERR_INVALID_STATE);cancelled=false;
 fail_save=true;assert(save_plus(&result)==ESP_FAIL&&s_plus_result_valid&&notifications==0);assert(access(copy,F_OK)!=0);
 fail_save=false;fail_close=true;int before=writes;assert(save_plus(&result)==ESP_FAIL&&writes==before&&s_plus_result_valid);assert(access(copy,F_OK)!=0);
 fail_close=false;assert(save_plus(&result)==ESP_OK&&!s_plus_result_valid&&notifications==1);
 check(s_plus_load_path,"original");check(existing,"existing");check(copy,"session");
 assert(save_plus(&result)==ESP_ERR_INVALID_STATE);
 char long_name[110];memset(long_name,'a',77);
 for(int index=77;index<109;index+=2){long_name[index]=(char)0xC3;long_name[index+1]=(char)0xA9;}
 long_name[109]=0;
 assert(snprintf(s_plus_load_path,sizeof(s_plus_load_path),"%s/%s",argv[1],long_name)<(int)sizeof(s_plus_load_path));
 s_plus_result_valid=true;assert(save_plus(&result)==ESP_OK);
 const char *saved_name=strrchr(last_saved,'/')+1;assert(strlen(saved_name)<110);
 assert(strncmp(saved_name,long_name,77)==0);assert(strcmp(saved_name+77,".session-0.nfc")==0);
 check(last_saved,"session");
 assert(snprintf(s_v_load_path,sizeof(s_v_load_path),"%s/v-card.nfc",argv[1])<(int)sizeof(s_v_load_path));
 original=fopen(s_v_load_path,"w");assert(original);fputs("v-original",original);assert(fclose(original)==0);
 snprintf(copy,sizeof(copy),"%s.session-0.nfc",s_v_load_path);
 assert(save_v_session(&result)==ESP_ERR_INVALID_STATE);
 s_v_result_valid=true;storage_ready=false;before=writes;assert(save_v_session(&result)==ESP_ERR_INVALID_STATE&&leases==0&&writes==before&&s_v_result_valid);storage_ready=true;active=true;assert(save_v_session(&result)==ESP_ERR_INVALID_STATE);active=false;
 cancelled=true;assert(save_v_session(&result)==ESP_ERR_INVALID_STATE);cancelled=false;
 int notified=notifications;
 fail_save=true;assert(save_v_session(&result)==ESP_FAIL&&s_v_result_valid&&notifications==notified);
 assert(access(copy,F_OK)!=0);check(s_v_load_path,"v-original");
 fail_save=false;fail_close=true;before=writes;
 assert(save_v_session(&result)==ESP_FAIL&&writes==before&&s_v_result_valid);
 assert(access(copy,F_OK)!=0);fail_close=false;
 assert(save_v_session(&result)==ESP_OK&&!s_v_result_valid&&notifications==notified+1);
 check(copy,"v-session");check(s_v_load_path,"v-original");
 assert(save_v_session(&result)==ESP_ERR_INVALID_STATE);assert(leases==0);
 return 0;
}
"""
def main():
    code=fixture.replace('/* PRODUCTION */',extract(SOURCE.read_text(),'static esp_err_t save_session_copy_reserved(')+'\n'+extract(SOURCE.read_text(),'static esp_err_t save_session_copy(')+'\n'+extract(SOURCE.read_text(),'static esp_err_t save_plus(')+'\n'+extract(SOURCE.read_text(),'static esp_err_t save_v_session('))
    with tempfile.TemporaryDirectory(prefix='plus-save-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test'),directory],check=True,timeout=10)
    print('Plus and NFC-V save: collisions, source preservation, retry, failed close/write and truthful success passed')
if __name__=='__main__':main()
