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


"""Exercise Classic service delegation, progress snapshots and cancellation."""
from pathlib import Path
import subprocess
import tempfile
from test_protocol_ownership import extract
ROOT=Path(__file__).resolve().parents[2]
fixture=r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
typedef int hb_nfc_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 2
typedef struct {char heading[32],lines[7][64];unsigned line_count;} nfc_protocol_result_t;
typedef struct {int sector,block,blocks_written,blocks_verified;} nfc_mfc_write_progress_t;
typedef struct {int blocks_written,blocks_verified,blocks_expected;} nfc_mfc_write_result_t;
static struct {nfc_protocol_result_t result;} s_status;
static char s_mfc_write_text[]="hello",s_mfc_write_path[]="/sdcard/nfc/dumps/mf.bin";
static bool cancelled,cancel_mid;
static unsigned calls,locked;
static int writer_error;
#define portENTER_CRITICAL(mux) do{assert(!locked);locked++;}while(0)
#define portEXIT_CRITICAL(mux) do{assert(locked);locked--;}while(0)
static bool cancel_requested(void){return cancelled;}
static void add_line(nfc_protocol_result_t *r,const char *format,...){
 assert(r->line_count<7);va_list args;va_start(args,format);vsnprintf(r->lines[r->line_count++],64,format,args);va_end(args);
}
static int invoke(bool (*cancel)(void *),void (*progress)(const nfc_mfc_write_progress_t *,void *),void *ctx,nfc_mfc_write_result_t *out){
 calls++;assert(!cancel(ctx));nfc_mfc_write_progress_t p={2,8,3,2};progress(&p,ctx);
 assert(!locked&&!strcmp(s_status.result.lines[0],"Sector 2 / block 8"));
 assert(!strcmp(s_status.result.lines[1],"3 written / 2 verified"));
 cancelled=cancel_mid;assert(cancel(ctx)==cancel_mid);out->blocks_written=3;out->blocks_verified=2;out->blocks_expected=47;return writer_error;
}
static int nfc_mfc_write_text_1k(const char *text,bool (*cancel)(void *),void (*progress)(const nfc_mfc_write_progress_t *,void *),void *ctx,nfc_mfc_write_result_t *out){assert(!strcmp(text,"hello"));return invoke(cancel,progress,ctx,out);}
static int nfc_mfc_write_data_1k(const char *path,bool (*cancel)(void *),void (*progress)(const nfc_mfc_write_progress_t *,void *),void *ctx,nfc_mfc_write_result_t *out){assert(!strcmp(path,s_mfc_write_path));return invoke(cancel,progress,ctx,out);}
/* PRODUCTION */
int main(void){
 nfc_protocol_result_t result={0};cancelled=true;assert(write_classic(&result,false)==ESP_ERR_INVALID_STATE&&calls==0);
 for(int text=0;text<2;text++)for(int failure=0;failure<2;failure++){
  cancelled=false;cancel_mid=failure;writer_error=failure?9:0;memset(&result,0,sizeof(result));
  assert(write_classic(&result,text)==writer_error);
  assert(!strcmp(result.lines[0],"2 / 47 blocks verified"));
  assert(result.line_count==(failure?4:3));
  if(failure)assert(strstr(result.lines[3],"Partial write"));
 }
 assert(calls==4);return 0;
}
"""
def main():
    source=(ROOT/'firmware_p4/components/Applications/nfc/nfc_protocol_service.c').read_text()
    functions=['static bool classic_write_cancel(', 'static void classic_write_progress(', 'static hb_nfc_err_t write_classic(']
    code=fixture.replace('/* PRODUCTION */','\n'.join(extract(source,name) for name in functions))
    with tempfile.TemporaryDirectory(prefix='classic-write-') as directory:
        root=Path(directory);(root/'test.c').write_text(code)
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'test.c'),'-o',str(root/'test')],check=True)
        subprocess.run([str(root/'test')],check=True,timeout=10)
    print('Classic service progress, cancellation, delegation and partial results passed')
if __name__=='__main__':main()
