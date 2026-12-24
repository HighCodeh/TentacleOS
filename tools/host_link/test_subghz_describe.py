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

"""Exercise bounded, radio-idle native description admission and cleanup."""
import subprocess
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / 'firmware_p4/components/Service/host_link/host_link_subghz.c').read_text()
body = source.split('    case SPI_ID_SUBGHZ_DESCRIBE: {', 1)[1].split('    case SPI_ID_SUBGHZ_CONFIG_GET:', 1)[0].rsplit('}', 1)[0]
info = source.split('    case SPI_ID_SUBGHZ_CAPTURE_INFO: {', 1)[1].split('    case SPI_ID_SUBGHZ_CAPTURE_SAVE:', 1)[0].rsplit('}', 1)[0]
stream = source.split('static void rx_poll_task(void *arg) {', 1)[1].split('    vTaskDelay(', 1)[0]
wire = (ROOT / 'firmware_p4/components/Service/spi_bridge/include/spi_protocol.h').read_text()
constants = '\n'.join(line for line in wire.splitlines() if line.startswith('#define SPI_SUBGHZ_RX_'))
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define SUBGHZ_DESCRIBE_MAX 2048U
#define SUBGHZ_REPLAY_DETAILS_SIZE 1024U
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_BUSY 3
#define SPI_STATUS_ERROR 1
#define SPI_STATUS_OK 0
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGE(...) ((void)0)
typedef int esp_err_t;
static bool active,audio,no_memory,unterminated;
static int calls,error;
static bool host_subghz_is_active(void){return active;}
static bool host_rf_audio_is_active(void){return audio;}
static void *heap_caps_malloc(size_t size,int caps){assert(caps==3);return no_memory?NULL:malloc(size);}
static int subghz_replay_describe(const char *fields,char *out,size_t capacity){
 assert(!strcmp(fields,"Protocol: Princeton\n"));assert(capacity==1024);calls++;
 if(unterminated)memset(out,'x',capacity);else strcpy(out,"Princeton 24bit\nKey:0x00555503\n");return error;
}
static int handle(const uint8_t *payload,uint16_t plen,uint8_t *out,uint16_t out_cap,uint16_t *out_len){
 *out_len=0;
"""
receivers = r"""
#include <stdatomic.h>
#include "subghz_types.h"
#define SPI_STATUS_NOT_FOUND 4
#define SUBGHZ_SEQUENCE_BYTES 4U
#define SUBGHZ_RX_HISTORY_CAPACITY 1U
#define SPI_CAT_SUBGHZ 9
#define SPI_ID_SUBGHZ_RX_FRAME 2
typedef struct {
 uint32_t seq, freq, pulse_count, frame_count, elapsed_ms;
 char name_buf[32]; bool decoded; subghz_data_t data;
} subghz_rx_result_t;
typedef struct { subghz_rx_result_t result; } entry_t;
static bool s_rx_run;
static atomic_bool s_owns_capture;
static subghz_rx_result_t s_capture_info, current;
static entry_t s_history_info;
static uint8_t pushed[64];
static bool subghz_receiver_get_result(subghz_rx_result_t *out){*out=current;return true;}
static bool subghz_receiver_history_get(uint32_t index,entry_t *entry){
 (void)index;(void)entry;return false;
}
static uint32_t read_sequence(const uint8_t *p){uint32_t seq;memcpy(&seq,p,sizeof(seq));return seq;}
static void host_link_emit_stream_generation(uint32_t generation,int cat,int op,uint8_t *buf,size_t n){
 assert(generation==7&&cat==9&&op==2&&n==31);memcpy(pushed,buf,n);
}
static int capture_info(const uint8_t *payload,uint16_t plen,uint8_t *out,uint16_t out_cap,uint16_t *out_len){
 *out_len=0;
""" + info + "}\nstatic void poll_once(void *arg) {\n" + stream + "break;}}\n"
tests = r"""
int main(void){
 const uint8_t fields[]="Protocol: Princeton\n";uint8_t out[1024];uint16_t length=0;
 current=(subghz_rx_result_t){.seq=8,.freq=433920000,.decoded=true,.name_buf="FramingOnly",
   .data={.protocol_name="FramingOnly",.is_format_only=true,.bit_count=56,
          .protocol_fields="Protocol: FramingOnly\nBit: 56\nCapture: Format only\n"}};
 uint8_t seq[]={8,0,0,0};
 assert(capture_info(seq,4,out,sizeof(out),&length)==SPI_STATUS_INVALID_ARG);
 atomic_store(&s_owns_capture,true);
 assert(capture_info(seq,4,out,16,&length)==SPI_STATUS_ERROR && length==0);
 assert(capture_info(seq,4,out,sizeof(out),&length)==SPI_STATUS_OK && length==strlen((char*)out));
 assert(strstr((char*)out,"Capture: Format only\nFrequency: 433920000"));
 assert(!strstr((char*)out,"Key:")&&!strstr((char*)out,"Serial:")&&!strstr((char*)out,"Button:"));
 seq[0]=9;assert(capture_info(seq,4,out,sizeof(out),&length)==SPI_STATUS_NOT_FOUND);
 s_rx_run=true;poll_once((void*)(uintptr_t)7);
 assert(pushed[4]==2&&pushed[9]==56&&pushed[19]==11&&!memcmp(pushed+20,"FramingOnly",11));
 for(size_t i=10;i<19;i++)assert(pushed[i]==0);
 current.data.is_format_only=false;poll_once((void*)(uintptr_t)7);assert(pushed[4]==1);
 current.decoded=false;poll_once((void*)(uintptr_t)7);assert(pushed[4]==0);
 assert(handle(fields,sizeof(fields)-1,out,sizeof(out),&length)==0&&length>0&&calls==1);
 assert(handle(NULL,2,out,sizeof(out),&length)==2);
 assert(handle(fields,0,out,sizeof(out),&length)==2);
 assert(handle(fields,2049,out,sizeof(out),&length)==2);
 assert(handle(fields,sizeof(fields),out,sizeof(out),&length)==2);
 assert(handle(fields,sizeof(fields)-1,out,1023,&length)==2);
 assert(handle(fields,sizeof(fields)-1,NULL,1024,&length)==2);
 active=true;assert(handle(fields,sizeof(fields)-1,out,1024,&length)==3);active=false;
 audio=true;assert(handle(fields,sizeof(fields)-1,out,1024,&length)==3);audio=false;
 no_memory=true;assert(handle(fields,sizeof(fields)-1,out,1024,&length)==1);no_memory=false;
 assert(calls==1);error=1;assert(handle(fields,sizeof(fields)-1,out,1024,&length)==1&&length==0);
 error=0;unterminated=true;assert(handle(fields,sizeof(fields)-1,out,1024,&length)==1&&length==0);
 puts("Native signal description bounds, busy state and cleanup passed");
}
"""
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / 'test.c').write_text(source.split('#include', 1)[0] + fixture + body + '}\n' + constants + receivers + tests)
    subprocess.run(['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Wextra', '-Werror',
                    '-I', str(ROOT / 'firmware_p4/components/Applications/SubGhz/include'),
                    '-fsanitize=address,undefined', str(path / 'test.c'), '-o', str(path / 'test')], check=True)
    subprocess.run([str(path / 'test')], check=True)
