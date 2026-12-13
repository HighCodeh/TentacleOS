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


"""Exercise Classic profile publication and listener cleanup using production functions."""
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
typedef struct {uint8_t uid[10],uid_len;int sector_count,total_blocks;} mfc_emu_card_data_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static mfc_emu_card_data_t s_classic_card;
static bool s_has_classic,cancelled,active;
static char s_classic_path[128]="/sdcard/nfc/dumps/card.bin";
static int load_error,start_error,starts,stops,delays,mode;
static bool cancel_requested(void){return cancelled;}
static int nfc_flipper_file_load_classic_dump(const char *path,mfc_emu_card_data_t *card){
 assert(strcmp(path,s_classic_path)==0);memset(card,0,sizeof(*card));card->uid[0]=1;card->uid_len=4;card->total_blocks=64;card->sector_count=16;return load_error;
}
static int nfc_listener_start_emu(const mfc_emu_card_data_t *card){
 assert(card==&s_classic_card);++starts;if(start_error)return start_error;active=true;return 0;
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
  s_has_classic=true;memset(&s_classic_card,0xaa,sizeof(s_classic_card));load_error=fail==1;cancelled=fail==2;
  int error=load_classic(&result);
  if(!fail)assert(error==0&&s_has_classic&&s_classic_card.total_blocks==64);
  else{mfc_emu_card_data_t zero={0};assert(error!=0&&!s_has_classic);assert(memcmp(&zero,&s_classic_card,sizeof(zero))==0);}
 }
 cancelled=false;s_has_classic=false;assert(emulate_classic(&result)==ESP_ERR_INVALID_STATE&&starts==0);
 s_has_classic=true;start_error=9;assert(emulate_classic(&result)==9&&stops==0);
 start_error=0;mode=0;assert(emulate_classic(&result)==0&&stops==3&&!active);
 cancelled=false;delays=stops=0;mode=1;assert(emulate_classic(&result)==ESP_FAIL&&stops==0&&!active);
 cancelled=false;load_error=0;s_has_file_identity=true;s_file_identity.uid_len=4;s_file_identity.uid[0]=9;
 assert(load_classic(&result)==ESP_ERR_INVALID_RESPONSE&&!s_has_classic);
 s_file_identity.uid[0]=1;
 assert(load_classic(&result)==ESP_OK&&s_has_classic);
 return 0;
}
"""
def main():
    source=SOURCE.read_text()
    code=fixture.replace('/* PRODUCTION */',extract(source,'static bool matches_file_identity(')+'\n'+extract(source,'static esp_err_t load_classic(')+'\n'+extract(source,'static esp_err_t emulate_classic('))
    with tempfile.TemporaryDirectory(prefix='classic-profile-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Classic profile publication, cancellation, start failure and delayed cleanup passed')
if __name__=='__main__':main()
