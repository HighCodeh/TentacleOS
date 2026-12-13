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

"""Exercise the production one-shot RAW capture worker and wire encoding."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_ir.c').read_text()
functions='\n'.join(extract(source,signature) for signature in (
 'static void encode_signal(const ir_data_t *d, uint8_t out[IR_EXTENDED_FRAME_LEN]) {',
 'static void emit_raw_capture(uint32_t generation) {',
 'static void ir_rx_task(void *arg) {'))
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#define ESP_OK 0
#define ESP_ERR_NOT_FOUND 1
#define ESP_ERR_TIMEOUT 2
#define ESP_LOGW(...) ((void)0)
#define IR_RAW_MAX_SYMBOLS 512
#define IR_RAW_HDR_LEN 6
#define IR_SYMBOL_BYTES 4
#define IR_PULSE_LEVEL_BIT 15
#define IR_DEFAULT_CARRIER 38000
#define IR_EXTENDED_FRAME_LEN 12
#define IR_FRAME_LEN 10
#define IR_RX_RECV_MS 200
#define IR_CLEANUP_POLL_MS 100
#define SPI_CAT_IR 8
#define SPI_ID_IR_RX_RAW_FRAME 8
#define SPI_ID_IR_RX_FRAME 5
#define pdMS_TO_TICKS(ms) (ms)
typedef int esp_err_t;
typedef struct {uint32_t duration0:15,level0:1,duration1:15,level1:1;} rmt_symbol_word_t;
typedef struct {uint8_t protocol;uint32_t address,command;bool repeat,extended;uint8_t nbits;} ir_data_t;
static atomic_bool s_rx_active,s_rx_run;
static bool s_raw_frames=true,s_extended_frames;
static int s_rx_started,init_error,receive_error,copy_error,cleanup_failures;
static size_t capture_count;
static unsigned emitted,closes,delays,deleted,receives;
static rmt_symbol_word_t s_rx_raw[IR_RAW_MAX_SYMBOLS];
static uint8_t s_rx_raw_frame[IR_RAW_HDR_LEN+IR_RAW_MAX_SYMBOLS*IR_SYMBOL_BYTES];
static int ir_rx_init(void){return init_error;}
static void xQueueOverwrite(int q,const int *error){assert(*error==init_error);}
static void ir_rx_prime(void){}
static int ir_receive(ir_data_t *data,unsigned wait){assert(wait==200);assert(++receives==1);return receive_error;}
static int ir_get_last_raw(rmt_symbol_word_t *out,size_t cap,size_t *count){
 assert(cap==512);*count=capture_count;if(copy_error)return copy_error;
 if(capture_count<=cap)for(size_t i=0;i<capture_count;i++)out[i]=(rmt_symbol_word_t){.duration0=123,.level0=1,.duration1=456,.level1=0};
 return ESP_OK;
}
static void host_link_emit_stream_generation(uint32_t generation,uint8_t cat,uint8_t op,const uint8_t *bytes,unsigned len){
 assert(generation==42 && cat==8 && op==8 && len==6+capture_count*4);
 assert(bytes[0]==0x70 && bytes[1]==0x94 && !bytes[2] && !bytes[3]);
 assert((bytes[4]|((unsigned)bytes[5]<<8))==capture_count);
 for(size_t i=6;i<len;i+=4)assert(bytes[i]==123 && bytes[i+1]==128 && bytes[i+2]==200 && bytes[i+3]==1);
 emitted++;
}
static int ir_close(void){closes++;if(cleanup_failures){cleanup_failures--;return -1;}return ESP_OK;}
static void vTaskDelay(unsigned ms){assert(ms==100);delays++;}
static void vTaskDelete(void *task){assert(!task);deleted++;}
/* PRODUCTION */
static void reset(void){init_error=receive_error=copy_error=cleanup_failures=0;capture_count=512;emitted=closes=delays=deleted=receives=0;s_rx_active=true;s_rx_run=true;}
int main(void){
 for(unsigned decoded=0;decoded<2;decoded++){
  reset();receive_error=decoded?ESP_OK:ESP_ERR_NOT_FOUND;cleanup_failures=2;
  ir_rx_task((void*)(uintptr_t)42);
  assert(emitted==1 && receives==1 && closes==3 && delays==2 && deleted==1 && !s_rx_active);
 }
 reset();init_error=-1;ir_rx_task((void*)(uintptr_t)42);assert(!receives&&!closes&&!emitted&&deleted==1&&!s_rx_active);
 reset();copy_error=-1;ir_rx_task((void*)(uintptr_t)42);assert(!emitted&&closes==1&&!s_rx_active);
 reset();capture_count=0;ir_rx_task((void*)(uintptr_t)42);assert(!emitted&&closes==1&&!s_rx_active);
 reset();capture_count=513;ir_rx_task((void*)(uintptr_t)42);assert(!emitted&&closes==1&&!s_rx_active);
 reset();s_rx_run=false;ir_rx_task((void*)(uintptr_t)42);assert(!receives&&!emitted&&closes==1&&!s_rx_active);
 puts("RAW one-shot capture, unknown protocols, 512-symbol encoding, errors and retained cleanup passed");
}
'''
with tempfile.TemporaryDirectory(prefix='highboy-ir-raw-') as tmp:
 path=Path(tmp);(path/'test.c').write_text(fixture.replace('/* PRODUCTION */',functions))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all',str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True,timeout=20)
