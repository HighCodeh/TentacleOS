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
source=(ROOT/'firmware_p4/components/Applications/LoRa/meshtastic/meshtastic_mesh.c').read_text()
def function(signature):
    start=source.index(signature);opening=source.index('{',start);depth=1;end=opening+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]+'\n'
native=''.join(function(sig) for sig in ('static void on_tx_done(void *ctx) {',
    'static void on_timeout(void *ctx) {', 'static esp_err_t transmit_wait('))
fixture=r'''#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stddef.h>
typedef int esp_err_t;
typedef uint32_t TickType_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_SIZE 1
#define ESP_ERR_TIMEOUT 2
#define ESP_LOGD(...) ((void)0)
#define MT_TX_IRQ_MARGIN_MS 250
#define pdMS_TO_TICKS(ms) (((ms)+tick_ms-1)/tick_ms)
static atomic_bool s_is_running,s_is_tx_active,s_is_tx_done,s_is_tx_timed_out;
static unsigned now_ms,done_at,timeout_at,cancel_at,rx_restarts,deadline_ms,tick_ms;
static int tx_error;
static void on_tx_done(void *ctx);
static void on_timeout(void *ctx);
static TickType_t xTaskGetTickCount(void) {return now_ms/tick_ms;}
static void vTaskDelay(unsigned ticks) {
 now_ms+=ticks*tick_ms;
 if(done_at && now_ms>=done_at){done_at=0;on_tx_done(NULL);}
 if(timeout_at && now_ms>=timeout_at){timeout_at=0;on_timeout(NULL);}
 if(cancel_at && now_ms>=cancel_at){cancel_at=0;s_is_running=false;}
}
static uint32_t sx1262_tx_timeout_ms(uint8_t len){return len ? deadline_ms : 0;}
static esp_err_t sx1262_transmit(const uint8_t *data,uint8_t len,uint32_t timeout) {
 assert(data && len && timeout==deadline_ms && s_is_tx_active);
 return tx_error;
}
static void sx1262_receive_continuous(void) {++rx_restarts;}
/* NATIVE */
static void reset(void) {
 now_ms=done_at=timeout_at=cancel_at=rx_restarts=0;deadline_ms=12000;tx_error=0;
 s_is_running=true;s_is_tx_active=false;s_is_tx_done=false;s_is_tx_timed_out=false;
}
int main(void) {
 uint8_t payload[200]={0};
 for(tick_ms=1;tick_ms<=10;tick_ms+=9) {
  reset();done_at=9000;
  assert(transmit_wait(payload,200)==ESP_OK && now_ms==9000 && !s_is_tx_active && rx_restarts==0);
  reset();timeout_at=12000;
  assert(transmit_wait(payload,200)==ESP_ERR_TIMEOUT && now_ms==12000 && rx_restarts==0);
  reset();assert(transmit_wait(payload,200)==ESP_ERR_TIMEOUT && now_ms==12250);
  reset();cancel_at=100;assert(transmit_wait(payload,200)==ESP_ERR_TIMEOUT && now_ms==100);
  reset();tx_error=ESP_FAIL;assert(transmit_wait(payload,200)==ESP_FAIL && now_ms==0 && !s_is_tx_active);
  reset();assert(transmit_wait(payload,0)==ESP_ERR_INVALID_SIZE && now_ms==0 && !s_is_tx_active);
  on_timeout(NULL);assert(rx_restarts==1);
 }
 puts("PASS actual Meshtastic 9-second TX, completion/timeout/missing IRQ, cancellation and 1/10 ms RTOS ticks");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp);(d/'test.c').write_text(fixture.replace('/* NATIVE */',native))
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
        '-fno-sanitize-recover=all',str(d/'test.c'),'-o',str(d/'test')],check=True)
    subprocess.run([str(d/'test')],check=True,timeout=15)
