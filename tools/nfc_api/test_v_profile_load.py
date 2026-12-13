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


"""Check production NFC-V load publication and stale-profile cleanup."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/nfc/nfc_protocol_service.c"


def main():
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_RESPONSE 3
static bool s_has_file_identity;
static struct {uint8_t uid[10],uid_len;} s_file_identity;
typedef struct {char heading[32];} nfc_protocol_result_t;
typedef struct {uint8_t uid[8],memory[32],block_size,afi,dsfid;uint16_t block_count;bool is_read_only;} iso15693_listener_card_t;
static iso15693_listener_card_t s_v_card;
static bool s_has_v,cancelled;
static int load_error;
static char s_v_load_path[]="/sdcard/nfc/dumps/test.nfc";
static bool cancel_requested(void){return cancelled;}
static int nfc_v_file_load(const char *path,iso15693_listener_card_t *out){
 assert(strcmp(path,s_v_load_path)==0);memset(out,0xa5,sizeof(*out));
 out->block_count=8;out->block_size=4;out->is_read_only=false;
 return load_error;
}
#define strlcpy test_strlcpy
static void test_strlcpy(char *out,const char *text,size_t size){snprintf(out,size,"%s",text);}
static void format_uid(const uint8_t *uid,size_t len,bool reversed,char *out,size_t size){
 assert(uid==s_v_card.uid&&len==8&&!reversed);snprintf(out,size,"UID");
}
static void add_line(nfc_protocol_result_t *result,const char *format,...){(void)result;(void)format;}
/* PRODUCTION */
int main(void){
 nfc_protocol_result_t result={0};
 for(unsigned mode=0;mode<3;mode++){
  s_has_v=true;memset(&s_v_card,0x5a,sizeof(s_v_card));
  load_error=mode==1?7:0;cancelled=mode==2;
  int error=load_v(&result);
  if(mode==0){assert(error==0&&s_has_v&&s_v_card.is_read_only);assert(s_v_card.memory[0]==0xa5);}
  else{assert(error==(mode==1?7:ESP_ERR_INVALID_STATE));assert(!s_has_v);
   for(size_t i=0;i<sizeof(s_v_card);i++)assert(((uint8_t*)&s_v_card)[i]==0);}
 }
 cancelled=false;load_error=0;s_has_file_identity=true;s_file_identity.uid_len=8;
 assert(load_v(&result)==ESP_ERR_INVALID_RESPONSE&&!s_has_v);
 memset(s_file_identity.uid,0xa5,8);
 assert(load_v(&result)==ESP_OK&&s_has_v);
 return 0;
}
"""
    fixture = fixture.replace("/* PRODUCTION */", extract(SOURCE.read_text(), "static bool matches_file_identity(")+"\n"+extract(SOURCE.read_text(), "static esp_err_t load_v("))
    with tempfile.TemporaryDirectory(prefix="nfc-v-load-") as directory:
        root = Path(directory)
        (root / "test.c").write_text(fixture)
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", str(root / "test.c"),
                        "-o", str(root / "test")], check=True)
        subprocess.run([str(root / "test")], check=True, timeout=10)
    print("NFC-V profile load publication tests passed")


if __name__ == "__main__":
    main()
