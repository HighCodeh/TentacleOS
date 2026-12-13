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

"""Exercise production AC wire admission, shared limits and checked cleanup."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/nfc_api'))
from test_emu_tx import extract
source=(ROOT/'firmware_p4/components/Service/host_link/host_link_ir.c').read_text()
function=extract(source,'esp_err_t host_ir_close_tx(void) {')+'\n'+extract(source,'static uint8_t send_ac(const uint8_t *payload, uint16_t length) {')+'\n'+extract(source,'void host_ir_stop_rx(void) {')
tx_cases=source[source.index('    case SPI_ID_IR_TX: {'):source.index('    case SPI_ID_IR_RX_START: {')]
function+='\nstatic uint8_t send_frame(uint16_t cmd,const uint8_t *payload,uint16_t plen){switch(cmd){'+tx_cases+'default:return 4;}}'
fixture=r'''
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "ir_ac_request.h"
#define IR_AC_PAYLOAD_LEN 5
#define SPI_ID_IR_TX 1
#define SPI_ID_IR_TX_RAW 2
#define IR_TX_MIN_PAYLOAD 10
#define IR_EXTENDED_FRAME_LEN 12
#define IR_RAW_HDR_LEN 6
typedef int ir_protocol_t;
typedef struct{ir_protocol_t protocol;uint32_t address,command;bool repeat,extended;uint8_t nbits;}ir_data_t;
#define IR_RAW_MAX_SYMBOLS 512
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 1
#define SPI_STATUS_BUSY 2
#define SPI_STATUS_ERROR 3
#define ESP_OK 0
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static atomic_bool s_rx_active,s_rx_run,s_tx_cleanup_pending;
#define pdMS_TO_TICKS(ms) (ms)
static void vTaskDelay(int ms){}
static bool host_ir_is_active(void){return s_rx_active||s_tx_cleanup_pending;}
static rmt_symbol_word_t s_raw[512];
static int init_error,send_error,close_error,inits,sends,closes,infos,warnings;
static size_t encoded=4;
static ir_ac_state_t received;
static void led_signal_warning(void){warnings++;}
static void led_signal_info(void){infos++;}
size_t ir_ac_encode(const ir_ac_state_t *state,rmt_symbol_word_t *out,size_t max){assert(out==s_raw&&max==512);received=*state;return encoded;}
uint32_t ir_ac_carrier_freq(ir_ac_protocol_t proto){return 38000;}
static int ir_tx_init(void){inits++;return init_error;}
static int ir_send_raw(const rmt_symbol_word_t *out,size_t count,uint32_t hz){assert(out==s_raw&&count==encoded&&hz==38000);sends++;return send_error;}
static int ir_send(const ir_data_t *data){assert(data->protocol==1&&data->address==0x1234);sends++;return send_error;}
static int ir_close(void){closes++;return close_error;}
/* PRODUCTION */
int main(void){
 uint8_t request[]={1,1,1,25,0};
 assert(send_ac(NULL,5)==SPI_STATUS_INVALID_ARG);
 for(int length=0;length<5;length++)assert(send_ac(request,length)==SPI_STATUS_INVALID_ARG);
 assert(send_ac(request,6)==SPI_STATUS_INVALID_ARG);
 request[1]=2;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);request[1]=1;
 for(int brand=1;brand<=6;brand++){
  request[0]=brand;request[3]=16;
  assert(send_ac(request,5)==((brand==1||brand==4||brand==5)?SPI_STATUS_INVALID_ARG:SPI_STATUS_OK));
 }
 request[0]=2;request[2]=0;request[3]=24;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);
 request[3]=25;assert(send_ac(request,5)==SPI_STATUS_OK);
 request[2]=2;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);
 request[4]=1;assert(send_ac(request,5)==SPI_STATUS_OK);
 request[1]=0;request[3]=0;assert(send_ac(request,5)==SPI_STATUS_OK);
 request[0]=7;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);request[0]=1;
 request[2]=5;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);request[2]=1;
 request[4]=4;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG);request[4]=0;
 int before=inits;s_rx_active=true;assert(send_ac(request,5)==SPI_STATUS_BUSY&&inits==before);s_rx_active=false;
 encoded=0;assert(send_ac(request,5)==SPI_STATUS_INVALID_ARG&&inits==before);encoded=4;
 int old_sends=sends,old_closes=closes;init_error=-1;assert(send_ac(request,5)==SPI_STATUS_ERROR&&sends==old_sends&&closes==old_closes+1);init_error=0;
 send_error=-1;assert(send_ac(request,5)==SPI_STATUS_ERROR);send_error=0;
 close_error=-1;assert(send_ac(request,5)==SPI_STATUS_ERROR);close_error=0;
 assert(s_tx_cleanup_pending);assert(send_ac(request,5)==SPI_STATUS_BUSY);close_error=-1;host_ir_stop_rx();assert(s_tx_cleanup_pending);close_error=0;host_ir_stop_rx();assert(!s_tx_cleanup_pending);
 assert(send_ac(request,5)==SPI_STATUS_OK);assert(received.protocol==1&&!received.power&&received.mode==1&&received.fan==0);

 uint8_t decoded[12]={1,0x34,0x12};
 int old_init=inits;assert(send_frame(1,decoded,9)==SPI_STATUS_INVALID_ARG&&inits==old_init);
 close_error=-1;assert(send_frame(1,decoded,12)==SPI_STATUS_ERROR&&s_tx_cleanup_pending);
 int old_send=sends;assert(send_frame(1,decoded,12)==SPI_STATUS_BUSY&&sends==old_send);
 close_error=0;host_ir_stop_rx();assert(!s_tx_cleanup_pending);
 assert(send_frame(1,decoded,12)==SPI_STATUS_OK);
 uint8_t raw[22]={0x70,0x94,0,0,4,0};
 assert(send_frame(2,raw,21)==SPI_STATUS_INVALID_ARG);
 close_error=-1;assert(send_frame(2,raw,22)==SPI_STATUS_ERROR&&s_tx_cleanup_pending);
 old_send=sends;assert(send_frame(2,raw,22)==SPI_STATUS_BUSY&&sends==old_send);
 close_error=0;host_ir_stop_rx();assert(!s_tx_cleanup_pending);
 assert(send_frame(2,raw,22)==SPI_STATUS_OK);
 assert(infos>0&&warnings>0);puts("AC limits, admission, RX ownership, TX errors and checked cleanup passed");
}
'''
with tempfile.TemporaryDirectory(prefix='highboy-ir-ac-') as tmp:
 path=Path(tmp);(path/'driver').mkdir();(path/'driver/rmt_types.h').write_text('#include <stdint.h>\ntypedef uint32_t rmt_symbol_word_t;\n');(path/'esp_err.h').write_text('typedef int esp_err_t;\n')
 (path/'test.c').write_text(fixture.replace('/* PRODUCTION */',function))
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(path),'-I'+str(ROOT/'firmware_p4/components/Service/ir/include'),str(path/'test.c'),'-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True,timeout=20)
