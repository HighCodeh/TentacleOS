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

"""Exercise the production console handler with real bounded stdio and injected failures."""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "firmware_p4/components/Service/host_link/host_link_state.c").read_text()
license_notice = source[:source.index("#include")]
function = source[source.index("static uint8_t do_console_exec("):source.index("\nuint8_t host_state_handle(")]
defines = "\n".join(re.findall(r"^#define STATE_CONSOLE_(?:LINE|CAPBUF|LOG_CHUNK|RESULT_TEXT)\s+.+$", source, re.M))
fixture = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define EXT_RAM_BSS_ATTR
#define ESP_OK 0
#define ESP_ERR_NOT_FOUND 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define ESP_ERR_NO_MEM 4
#define ESP_ERR_TIMEOUT 5
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_UNSUPPORTED 3
#define SPI_STATUS_INVALID_ARG 4
#define SPI_STATUS_NOT_FOUND 5
#define SPI_STATUS_BUSY 6
typedef int esp_err_t;
static bool s_console_exec_enabled=true;
static _Thread_local bool s_console_capturing;
static bool fail_open,fail_buffer,fail_flush,fail_tell,fail_close;
static int run_error,exit_code,run_count,close_count;
static size_t output_size,emitted_length;
static char emitted[32768];
static FILE *original_stdout;
static FILE *capture_open(void *buffer,size_t size,const char *mode){
 return fail_open?NULL:fmemopen(buffer,size,mode);
}
static int capture_buffer(FILE *file,char *buffer,int mode,size_t size){
 return fail_buffer?-1:setvbuf(file,buffer,mode,size);
}
static int capture_flush(FILE *file){int result=fflush(file);return fail_flush?EOF:result;}
static long capture_tell(FILE *file){return fail_tell?-1:ftell(file);}
static int capture_close(FILE *file){close_count++;int result=fclose(file);return fail_close?EOF:result;}
static const char *esp_err_to_name(int error){
 switch(error){case ESP_ERR_NOT_FOUND:return "ESP_ERR_NOT_FOUND";
 case ESP_ERR_INVALID_ARG:return "ESP_ERR_INVALID_ARG";
 case ESP_ERR_INVALID_STATE:return "ESP_ERR_INVALID_STATE";
 case ESP_ERR_TIMEOUT:return "ESP_ERR_TIMEOUT";
 case ESP_ERR_NO_MEM:return "ESP_ERR_NO_MEM";default:return "ESP_FAIL";}
}
static int esp_console_run(const char *line,int *result){
 assert(!strcmp(line,"battery"));assert(stdout!=original_stdout);assert(s_console_capturing);run_count++;
 if(run_error)return run_error;
 *result=exit_code;
 for(size_t i=0;i<output_size;i++)fputc('A',stdout);
 return ESP_OK;
}
static void host_link_emit_console(const char *text,size_t length){
 assert(stdout==original_stdout);assert(!s_console_capturing);assert(length<=200);
 assert(emitted_length+length<sizeof(emitted));
 memcpy(emitted+emitted_length,text,length);emitted_length+=length;emitted[emitted_length]=0;
}
#define fmemopen capture_open
#define setvbuf capture_buffer
#define fflush capture_flush
#define ftell capture_tell
#define fclose capture_close
"""
tests = r"""
static void reset(void){
 fail_open=fail_buffer=fail_flush=fail_tell=fail_close=false;
 run_error=exit_code=run_count=close_count=0;
 output_size=emitted_length=0;emitted[0]=0;s_console_exec_enabled=true;
 assert(stdout==original_stdout);assert(!s_console_capturing);
}
static int run(void){return do_console_exec((const uint8_t *)"battery",7);}
int main(void){
 original_stdout=stdout;
 reset();output_size=513;assert(run()==SPI_STATUS_OK);
 assert(run_count==1&&close_count==1&&emitted_length==513);
 for(size_t i=0;i<emitted_length;i++)assert(emitted[i]=='A');
 assert(stdout==original_stdout);
 reset();assert(run()==SPI_STATUS_OK);assert(emitted_length==0);
 reset();s_console_exec_enabled=false;assert(run()==SPI_STATUS_UNSUPPORTED);assert(run_count==0);
 reset();assert(do_console_exec(NULL,7)==SPI_STATUS_INVALID_ARG);
 assert(do_console_exec((uint8_t *)"",0)==SPI_STATUS_INVALID_ARG);
 assert(do_console_exec((uint8_t *)"battery",256)==SPI_STATUS_INVALID_ARG);
 assert(do_console_exec((uint8_t *)"battery\0extra",13)==SPI_STATUS_INVALID_ARG);assert(run_count==0);
 reset();fail_open=true;assert(run()==SPI_STATUS_ERROR);assert(run_count==0&&close_count==0);
 assert(strstr(emitted,"not executed"));
 reset();fail_buffer=true;assert(run()==SPI_STATUS_ERROR);assert(run_count==0&&close_count==1);
 assert(strstr(emitted,"not executed"));
 int errors[]={ESP_ERR_NOT_FOUND,ESP_ERR_INVALID_ARG,ESP_ERR_INVALID_STATE,ESP_ERR_NO_MEM,ESP_ERR_TIMEOUT};
 int statuses[]={SPI_STATUS_NOT_FOUND,SPI_STATUS_INVALID_ARG,SPI_STATUS_ERROR,SPI_STATUS_ERROR,SPI_STATUS_BUSY};
 for(size_t i=0;i<sizeof(errors)/sizeof(errors[0]);i++){
  reset();run_error=errors[i];assert(run()==statuses[i]);
  assert(strstr(emitted,esp_err_to_name(errors[i])));assert(close_count==1);
  if(errors[i]==ESP_ERR_TIMEOUT)assert(strstr(emitted,"busy; command was not executed"));
 }
 reset();exit_code=17;output_size=3;assert(run()==SPI_STATUS_ERROR);
 assert(!strncmp(emitted,"AAA",3)&&strstr(emitted,"status 17"));
 reset();output_size=STATE_CONSOLE_CAPBUF-1;assert(run()==SPI_STATUS_OK);
 assert(emitted_length==STATE_CONSOLE_CAPBUF-1);
 reset();output_size=STATE_CONSOLE_CAPBUF;assert(run()==SPI_STATUS_ERROR);
 assert(strstr(emitted,"output incomplete"));
 reset();output_size=STATE_CONSOLE_CAPBUF*2;assert(run()==SPI_STATUS_ERROR);
 assert(emitted_length<STATE_CONSOLE_CAPBUF+200);assert(strstr(emitted,"output incomplete"));
 for(size_t i=0;i<STATE_CONSOLE_CAPBUF-1;i++)assert(emitted[i]=='A');
 bool *faults[]={&fail_flush,&fail_tell,&fail_close};
 for(size_t i=0;i<sizeof(faults)/sizeof(faults[0]);i++){
  reset();*faults[i]=true;output_size=10;assert(run()==SPI_STATUS_ERROR);
  assert(strstr(emitted,"output incomplete"));assert(close_count==1);assert(stdout==original_stdout);
 }
 reset();output_size=2;assert(run()==SPI_STATUS_OK);assert(!strcmp(emitted,"AA"));
 assert(stdout==original_stdout);assert(!s_console_capturing);
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "test.c").write_text(license_notice + fixture + defines + "\n" + function + tests)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(path / "test.c"),
                    "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
print("Console execution status, bounded output and stdio cleanup tests passed")
