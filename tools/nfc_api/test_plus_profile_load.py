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


"""Exercise Plus profile publication and listener cleanup using production functions."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/'firmware_p4/components/Applications/nfc/nfc_protocol_service.c'
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_RESPONSE 3
static bool s_has_file_identity;
static struct {uint8_t uid[10],uid_len;} s_file_identity;
#define PROFILE_LISTENER_POLL_MS 20
#define pdMS_TO_TICKS(value) (value)
typedef struct {uint8_t uid[10],uid_len;} t4t_emu_identity_t;
typedef struct {t4t_emu_identity_t identity;unsigned block_count;char card_type[32];} nfc_plus_file_t;
typedef struct {int marker;} mfp_listener_config_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static nfc_plus_file_t s_plus_card;
static bool s_has_plus_profile,s_plus_result_valid,cancelled,active;
static char s_plus_load_path[128]="/sdcard/nfc/dumps/card.nfc";
static int load_error,start_error,starts,stops,delays,mode;
static bool mutable_mode;
static bool cancel_requested(void){return cancelled;}
static int nfc_plus_file_load(const char *path,nfc_plus_file_t *card){
 assert(strcmp(path,s_plus_load_path)==0);memset(card,0,sizeof(*card));card->identity.uid[0]=1;card->identity.uid_len=4;card->block_count=64;strcpy(card->card_type,"Plus 1K");return load_error;
}
static void nfc_plus_file_listener(nfc_plus_file_t *card,mfp_listener_config_t *config){assert(card==&s_plus_card);config->marker=123;}
static void nfc_plus_file_listener_mutable(nfc_plus_file_t *card,mfp_listener_config_t *config){nfc_plus_file_listener(card,config);config->marker=456;}
static int nfc_listener_start_plus(const t4t_emu_identity_t *identity,const mfp_listener_config_t *config){
 assert(identity==&s_plus_card.identity&&config->marker==(mutable_mode?456:123));++starts;if(start_error)return start_error;active=true;return 0;
}
static bool nfc_listener_is_active(void){return active;}
static void nfc_listener_stop(void){assert(cancelled);if(++stops==3)active=false;}
static void vTaskDelay(unsigned ticks){assert(ticks==20);assert(++delays<10);if(mode==0)cancelled=true;else active=false;}
static void format_uid(const uint8_t *uid,size_t count,bool reverse,char *out,size_t size){(void)uid;(void)count;(void)reverse;snprintf(out,size,"01020304");}
#define strlcpy(out,text,size) snprintf(out,size,"%s",text)
static void add_line(nfc_protocol_result_t *result,const char *text,...){(void)result;(void)text;}
/* PRODUCTION */
int main(void){
 nfc_protocol_result_t result={0};
 for(int fail=0;fail<3;fail++){
  s_has_plus_profile=true;memset(&s_plus_card,0xaa,sizeof(s_plus_card));load_error=fail==1;cancelled=fail==2;
  int error=load_plus(&result);
  if(!fail)assert(error==0&&s_has_plus_profile&&s_plus_card.block_count==64);
  else{nfc_plus_file_t zero={0};assert(error!=0&&!s_has_plus_profile);assert(memcmp(&zero,&s_plus_card,sizeof(zero))==0);}
 }
 cancelled=false;s_has_plus_profile=false;assert(emulate_plus(&result,mutable_mode)==ESP_ERR_INVALID_STATE&&starts==0);
 s_has_plus_profile=true;start_error=9;assert(emulate_plus(&result,mutable_mode)==9&&stops==0);
 start_error=0;mode=0;assert(emulate_plus(&result,mutable_mode)==0&&stops==3&&!active);
 cancelled=false;delays=stops=0;mode=1;assert(emulate_plus(&result,mutable_mode)==ESP_FAIL&&stops==0&&!active);
 cancelled=false;delays=stops=0;mode=0;mutable_mode=true;
 assert(emulate_plus(&result,true)==0&&stops==3&&!active&&s_plus_result_valid);
 cancelled=false;load_error=0;s_has_file_identity=true;s_file_identity.uid_len=4;s_file_identity.uid[0]=9;
 assert(load_plus(&result)==ESP_ERR_INVALID_RESPONSE&&!s_has_plus_profile);
 s_file_identity.uid[0]=1;
 assert(load_plus(&result)==ESP_OK&&s_has_plus_profile);
 return 0;
}
"""
def main():
    source=SOURCE.read_text()
    code=fixture.replace('/* PRODUCTION */',extract(source,'static bool matches_file_identity(')+'\n'+extract(source,'static esp_err_t load_plus(')+'\n'+extract(source,'static esp_err_t emulate_plus('))
    with tempfile.TemporaryDirectory(prefix='plus-profile-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Plus profile publication, cancellation, start failure and delayed cleanup passed')
if __name__=='__main__':main()
