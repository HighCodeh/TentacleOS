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

"""Exercise the production TX_RAW handler with fake time and the real native worker."""
import os
from pathlib import Path
import re
import runpy
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'firmware_p4/components/Service/host_link/host_link_subghz.c'
NOTICE = Path(__file__).read_text().split('"""', 1)[0].split('\n', 1)[1]
C_NOTICE = '\n'.join('//' + line[1:] if line.startswith('#') else line
                     for line in NOTICE.splitlines()) + '\n'


def handler():
    source = SOURCE.read_text()
    case = source.split('    case SPI_ID_SUBGHZ_TX_RAW: {', 1)[1]
    body = case.split('    case SPI_ID_SUBGHZ_REPLAY:', 1)[0].rsplit('}', 1)[0]
    defines = '\n'.join(re.findall(r'^#define SUBGHZ_TX_.*$', source, re.M))
    return defines + '''
#define SPI_STATUS_OK 0
#define SPI_STATUS_INVALID_ARG 2
#define SPI_STATUS_ERROR 3
#define SPI_STATUS_BUSY 4
static void *s_rx_task, *s_spec_task;
static int32_t s_tx_timings[SUBGHZ_TX_MAX_TIMINGS];
static uint8_t actual_host_tx_raw(const uint8_t *payload, uint16_t plen) {
''' + body + '\n}\n'


DETERMINISTIC = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
typedef uint32_t TickType_t;
typedef struct { bool is_busy; esp_err_t error; } subghz_tx_status_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_TIMEOUT 0x107
static unsigned tick_ms=1, init_calls, send_calls, stop_calls;
static int64_t now_us, finish_us, failure_us;
static bool prior_busy, queued, stopped, early_stop, never_finishes;
static esp_err_t init_error, send_error, worker_error, cleanup_error;
#define pdMS_TO_TICKS(ms) ((ms)/tick_ms)
static int64_t esp_timer_get_time(void) { return now_us; }
static void vTaskDelay(TickType_t ticks) { assert(ticks); now_us+=(int64_t)ticks*tick_ms*1000; }
static esp_err_t subghz_tx_init(void) { ++init_calls;return init_error; }
static esp_err_t subghz_tx_send_raw(const int32_t *timings, size_t count) {
  ++send_calls;
  if(send_error) return send_error;
  queued=true;
  finish_us=0;
  for(size_t i=0;i<count;++i) finish_us+=timings[i]<0 ? -(int64_t)timings[i] : timings[i];
  if(never_finishes) finish_us=INT64_MAX;
  return ESP_OK;
}
static void subghz_tx_get_status(subghz_tx_status_t *out) {
  out->is_busy=prior_busy || (queued && !stopped && now_us<finish_us);
  out->error=stopped ? cleanup_error : queued && now_us>=failure_us ? worker_error : ESP_OK;
}
static void subghz_tx_stop(void) {
  ++stop_calls;
  early_stop=queued && now_us<finish_us;
  stopped=true;
}
/* HANDLER */
static void reset(void) {
  now_us=finish_us=0;failure_us=10000;
  init_calls=send_calls=stop_calls=0;
  prior_busy=queued=stopped=early_stop=never_finishes=false;
  init_error=send_error=worker_error=cleanup_error=ESP_OK;
  s_rx_task=s_spec_task=NULL;
}
static uint8_t submit(const int32_t *pulses, uint16_t count) {
  uint8_t payload[2+512*sizeof(int32_t)]={count&255,count>>8};
  memcpy(payload+2,pulses,count*sizeof(*pulses));
  return actual_host_tx_raw(payload,2+count*sizeof(*pulses));
}
int main(void) {
  int32_t pulses[512]={-50000,350,-700};
  for(tick_ms=1;tick_ms<=100;tick_ms*=10) {
    reset();assert(submit(pulses,3)==SPI_STATUS_OK);
    assert(init_calls==1 && send_calls==1 && stop_calls==1 && !early_stop && now_us>=51050);
    reset();never_finishes=true;
    assert(submit(pulses,3)==SPI_STATUS_ERROR && stop_calls==1 && early_stop);
    assert(now_us>=2051050 && now_us<2051050+(tick_ms<10?10:tick_ms)*1000);
  }
  tick_ms=1;
  reset();worker_error=ESP_FAIL;
  assert(submit(pulses,3)==SPI_STATUS_ERROR && stop_calls==1 && early_stop);
  reset();cleanup_error=ESP_FAIL;
  assert(submit(pulses,3)==SPI_STATUS_ERROR && stop_calls==1 && !early_stop);
  reset();init_error=ESP_FAIL;
  assert(submit(pulses,3)==SPI_STATUS_ERROR && init_calls==1 && !send_calls && !stop_calls);
  reset();send_error=ESP_FAIL;
  assert(submit(pulses,3)==SPI_STATUS_ERROR && stop_calls==1);
  reset();prior_busy=true;
  assert(submit(pulses,3)==SPI_STATUS_BUSY && !init_calls && !stop_calls);
  reset();s_rx_task=(void *)1;
  assert(submit(pulses,3)==SPI_STATUS_BUSY && !init_calls && !stop_calls);
  reset();s_spec_task=(void *)1;
  assert(submit(pulses,3)==SPI_STATUS_BUSY && !init_calls && !stop_calls);
  reset();pulses[0]=-2000000;
  assert(submit(pulses,1)==SPI_STATUS_OK && now_us==2000000 && !early_stop);
  for(unsigned i=0;i<512;++i) pulses[i]=i&1 ? -1 : 1;
  reset();assert(submit(pulses,512)==SPI_STATUS_OK && !early_stop);
  int32_t invalid[]={0,INT32_MIN,2000001,-2000001};
  for(unsigned i=0;i<4;++i) {
    reset();assert(submit(&invalid[i],1)==SPI_STATUS_INVALID_ARG && !init_calls && !stop_calls);
  }
  reset();pulses[0]=2000000;pulses[1]=1;
  assert(submit(pulses,2)==SPI_STATUS_INVALID_ARG && !init_calls);
  uint8_t bad_count[]={1,2};
  assert(actual_host_tx_raw(bad_count,2)==SPI_STATUS_INVALID_ARG);
  bad_count[0]=1;bad_count[1]=0;
  assert(actual_host_tx_raw(bad_count,2)==SPI_STATUS_INVALID_ARG);
  assert(actual_host_tx_raw(NULL,0)==SPI_STATUS_INVALID_ARG);
  assert(submit(pulses,0)==SPI_STATUS_INVALID_ARG);
  puts("PASS actual TX_RAW handler: completion, waveform deadline, 1/10/100ms ticks, worker/queue/start/cleanup failures, busy ownership and pulse bounds");
}
'''

NATIVE_MAIN = r'''
int64_t esp_timer_get_time(void) {
  struct timespec now;assert(clock_gettime(CLOCK_MONOTONIC,&now)==0);
  return (int64_t)now.tv_sec*1000000+now.tv_nsec/1000;
}
/* HANDLER */
static uint8_t submit(void) {
  int32_t timings[]={-50000,350,-700};
  uint8_t payload[2+sizeof(timings)]={3,0};
  memcpy(payload+2,timings,sizeof(timings));
  return actual_host_tx_raw(payload,sizeof(payload));
}
int main(void) {
  unsigned returned_ok=0, transmissions=0;
  for(unsigned trial=0;trial<100;++trial) {
    s_fault=0;s_radio_fail=0;s_transmissions=0;s_tx_entered=false;
    if(submit()==SPI_STATUS_OK) ++returned_ok;
    join_worker();transmissions+=s_transmissions;
  }
  assert(returned_ok==100 && transmissions==100);
  s_fault=7;s_tx_entered=false;
  assert(submit()==SPI_STATUS_ERROR);join_worker();
  s_fault=8;s_tx_entered=false;
  assert(submit()==SPI_STATUS_ERROR);join_worker();
  s_fault=0;s_tx_entered=false;s_delete_fail=1;
  assert(submit()==SPI_STATUS_ERROR);join_worker();
  printf("PASS actual host handler + native worker: 100 OK / %u completed RMT jobs; DMA error, timeout and cleanup error never return OK\n",transmissions);
  return 0;
}
'''


def main():
    compiler = shlex.split(os.environ.get('CC', 'cc'))
    sanitizers = os.environ.get('HIGHBOY_SANITIZERS', 'address,undefined')
    original_run = subprocess.run
    native_compiled = False
    with tempfile.TemporaryDirectory(prefix='highboy-host-subghz-') as tmp:
        directory = Path(tmp)
        source = directory / 'handler.c'
        source.write_text(C_NOTICE + DETERMINISTIC.replace('/* HANDLER */', handler()))
        executable = directory / 'handler'
        subprocess.run([*compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all',
                        str(source), '-o', str(executable)], check=True)
        subprocess.run([str(executable)], check=True, timeout=30)
        fixture = (ROOT / 'tools/subghz_api/test_native_tx.c').read_text()
        start = fixture.index('int main(void) {')
        end = fixture.index('\nesp_err_t rmt_new_simple_encoder', start)
        native = directory / 'native.c'
        native.write_text(fixture[:start] + NATIVE_MAIN.replace('/* HANDLER */', handler()) + fixture[end:])

        def native_only(args, *a, **kw):
            nonlocal native_compiled
            if isinstance(args, list):
                args = [str(x).replace('-fsanitize=address,undefined', '-fsanitize=' + sanitizers)
                        for x in args]
            if isinstance(args, list) and any(str(x).endswith('/test_native_tx.c') for x in args):
                args = [str(native) if str(x).endswith('/test_native_tx.c') else
                        str(x).replace('-fsanitize=address,undefined', '-fsanitize=' + sanitizers)
                        for x in args]
                args.append('-Wno-unused-function')
                native_compiled = True
                return original_run(args, *a, **kw)
            if native_compiled:
                result = original_run(args, *a, **kw)
                raise SystemExit(result.returncode)
            return original_run(args, *a, **kw)

        try:
            subprocess.run = native_only
            suite = runpy.run_path(str(ROOT / 'tools/subghz_api/test_subghz_api.py'))
            suite['main'](native_tx_only=True)
        except SystemExit as result:
            if result.code:
                raise
        finally:
            subprocess.run = original_run
        assert native_compiled


if __name__ == '__main__':
    main()
