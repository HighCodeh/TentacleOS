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


from pathlib import Path
import subprocess, tempfile
ROOT=Path(__file__).resolve().parents[3]
DRIVER=ROOT/'firmware_p4/components/Drivers/sx1262'
def function(source, signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
source=(DRIVER/'sx1262_radio.c').read_text()
native=''.join(function(source,sig) for sig in ('static esp_err_t apply_rx_gain(void) {',
    'esp_err_t sx1262_radio_receive_single(', 'esp_err_t sx1262_radio_receive_continuous('))
native+=function((DRIVER/'sx1262.c').read_text(),'static uint8_t compute_ldro(uint8_t sf, uint8_t bw) {')
fixture=r'''#include <assert.h>
#include <stdio.h>
#include "sx1262_types.h"
#include "sx1262_regs.h"
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
static sx1262_hal_t *s_hal;
static sx1262_config_t *s_config;
static bool s_needs_reinit;
static sx1262_state_t state=SX1262_STATE_STDBY_RC;
static int cmd_error, gain_error;
static unsigned gains, rx, antenna_on;
static uint8_t gain_value, rx_params[3];
static void antenna(void *ctx, uint8_t mode) {(void)ctx;antenna_on=mode==SX1262_ANT_RX;}
static sx1262_state_t sx1262_fsm_get_state(void) {return state;}
static esp_err_t sx1262_fsm_transition(sx1262_state_t next) {state=next;return ESP_OK;}
static void sx1262_fsm_on_irq_complete(void) {state=SX1262_STATE_STDBY_RC;}
static esp_err_t sx1262_cmd_write_register(sx1262_hal_t *hal,uint16_t addr,const uint8_t *v,size_t n) {
 assert(hal==s_hal && addr==0x08ac && n==1 && state==SX1262_STATE_STDBY_RC);
 ++gains;gain_value=*v;return gain_error;
}
static esp_err_t sx1262_cmd_write(sx1262_hal_t *hal,uint8_t op,const uint8_t *v,size_t n) {
 assert(hal==s_hal);
 if(cmd_error)return cmd_error;
 if(op==SX1262_OP_SET_RX) {
  assert(gains>rx && antenna_on && state==SX1262_STATE_RX && n==3);
  ++rx;for(unsigned i=0;i<3;++i)rx_params[i]=v[i];
 }
 return ESP_OK;
}
/* NATIVE */
int main(void) {
 assert(sx1262_radio_receive_continuous()==ESP_ERR_INVALID_STATE);
 sx1262_hal_t hal={.set_antenna=antenna};sx1262_config_t config={.is_rx_boosted=true};
 s_hal=&hal;s_config=&config;
 assert(sx1262_radio_receive_continuous()==ESP_OK && gain_value==0x96);
 assert(rx_params[0]==255 && rx_params[1]==255 && rx_params[2]==255);
 assert(sx1262_radio_receive_single(5)==ESP_OK && gain_value==0x96);
 assert(rx_params[0]==0 && rx_params[1]==1 && rx_params[2]==64);
 config.is_rx_boosted=false;
 assert(sx1262_radio_receive_single(0)==ESP_OK && gain_value==0x94);
 assert(rx_params[0]==0 && rx_params[1]==0 && rx_params[2]==0);
 unsigned old_rx=rx;
 gain_error=ESP_FAIL;state=SX1262_STATE_STDBY_RC;
 assert(sx1262_radio_receive_continuous()==ESP_FAIL && rx==old_rx);
 gain_error=0;cmd_error=ESP_FAIL;state=SX1262_STATE_RX;
 assert(sx1262_radio_receive_single(5)==ESP_FAIL && rx==old_rx);
 cmd_error=0;s_needs_reinit=true;
 assert(sx1262_radio_receive_continuous()==ESP_ERR_INVALID_STATE);
 assert(compute_ldro(12,SX1262_LORA_BW_250)==1);
 assert(compute_ldro(11,SX1262_LORA_BW_250)==0);
 assert(compute_ldro(11,SX1262_LORA_BW_125)==1);
 assert(compute_ldro(10,SX1262_LORA_BW_62)==1);
 assert(compute_ldro(9,SX1262_LORA_BW_62)==0);
 assert(compute_ldro(7,SX1262_LORA_BW_7)==1);
 assert(compute_ldro(13,SX1262_LORA_BW_125)==0);
 puts("PASS actual RX gain commands, RX single/continuous ordering, bus errors, cold sleep, LDRO bandwidth boundaries");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    (d/'esp_err.h').write_text('#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_STATE 1\n')
    (d/'test.c').write_text(fixture.replace('/* NATIVE */',native))
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
        '-fno-sanitize-recover=all','-I'+str(d),'-I'+str(DRIVER/'include'),
        str(d/'test.c'),'-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True,timeout=15)
