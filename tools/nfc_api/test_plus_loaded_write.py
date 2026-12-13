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


"""Check loaded Plus writes avoid reloading a changed source file."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define ESP_OK 0
#define HB_NFC_OK 0
#define ESP_ERR_INVALID_STATE 2
typedef int hb_nfc_err_t;
typedef int nfc_iso14443a_data_t;
typedef struct {char heading[32];} nfc_protocol_result_t;
static bool s_plus_write_pending,s_plus_write_loaded,s_has_plus_profile,s_plus_write_encrypted,cancelled;
static int s_plus_card,loads,selects,writes,load_error,select_error,write_error;
static char s_plus_write_path[32];
static bool cancel_requested(void){return cancelled;}
static int nfc_plus_file_load(const char *path,int *card){assert(path==s_plus_write_path);assert(card==&s_plus_card);++loads;return load_error;}
static int select_type_a(int *identity){(void)identity;++selects;return select_error;}
static int nfc_plus_poller_write(int *identity,int *card,bool encrypted,bool (*cancel)(void),uint16_t *written){
 (void)identity;assert(card==&s_plus_card);assert(encrypted==s_plus_write_encrypted);assert(cancel==cancel_requested);++writes;*written=1;return write_error;
}
static void add_line(nfc_protocol_result_t *result,const char *text,...){(void)result;(void)text;}
/* PRODUCTION */
int main(void){
 nfc_protocol_result_t result={0};assert(write_plus(&result)==ESP_ERR_INVALID_STATE);
 s_plus_write_pending=s_plus_write_loaded=s_has_plus_profile=true;
 assert(write_plus(&result)==0&&loads==0&&selects==1&&writes==1);
 assert(!s_plus_write_loaded&&!s_plus_write_pending);assert(write_plus(&result)==ESP_ERR_INVALID_STATE);
 s_plus_write_pending=true;assert(write_plus(&result)==0&&loads==1&&writes==2);
 s_plus_write_pending=s_plus_write_loaded=true;s_has_plus_profile=false;
 assert(write_plus(&result)==ESP_ERR_INVALID_STATE&&selects==2&&writes==2);
 s_plus_write_pending=s_plus_write_loaded=s_has_plus_profile=cancelled=true;
 assert(write_plus(&result)==ESP_ERR_INVALID_STATE&&selects==2&&writes==2);cancelled=false;
 s_plus_write_pending=s_plus_write_loaded=true;select_error=7;
 assert(write_plus(&result)==7&&writes==2);select_error=0;
 s_plus_write_pending=s_plus_write_loaded=true;write_error=8;
 assert(write_plus(&result)==8&&writes==3&&loads==1);
 return 0;
}
"""
def main():
    source=(ROOT/'firmware_p4/components/Applications/nfc/nfc_protocol_service.c').read_text()
    code=fixture.replace('/* PRODUCTION */',extract(source,'static hb_nfc_err_t write_plus('))
    with tempfile.TemporaryDirectory(prefix='plus-write-') as directory:
        path=Path(directory);(path/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(path/'test.c'),'-o',str(path/'test')],check=True)
        subprocess.run([str(path/'test')],check=True,timeout=10)
    print('Plus loaded write: snapshot, one-shot admission, cancellation and propagated errors passed')
if __name__=='__main__':main()
