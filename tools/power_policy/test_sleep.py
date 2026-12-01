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

"""Run the production sleep coordinator against fault-injecting hardware fakes."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
HERE=Path(__file__).resolve().parent
MODULE=ROOT/'firmware_p4/components/Service/power_manager'
def main():
    notice=(HERE/'sleep_fixture.h').read_text().split('#ifndef')[0]
    with tempfile.TemporaryDirectory(prefix='highboy-sleep-') as tmp:
        tmp=Path(tmp)
        for name in ('esp_err','spi_protocol','esp_log','esp_sleep','esp_timer','board_pins','board_service','connection_settings','battery_service',
                     'input_manager','led_control','power_manager','resource_mgr','spi_bridge',
                     'storage_init','tos_app_mgr','tusb_desc'):
            (tmp/(name+'.h')).write_text(notice+'#include "sleep_fixture.h"\n')
        (tmp/'freertos').mkdir()
        (tmp/'freertos/FreeRTOS.h').write_text(notice+'#include "sleep_fixture.h"\n')
        binary=tmp/'test_sleep' 
        subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-std=c11','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I',str(tmp),'-I',str(HERE),'-I',str(MODULE),'-I',str(MODULE/'include'),
                        str(HERE/'test_sleep.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        gate=tmp/'resource'
        (gate/'freertos').mkdir(parents=True)
        (gate/'esp_err.h').write_text(notice+"#pragma once\ntypedef int esp_err_t;\nenum {ESP_OK,ESP_FAIL,ESP_ERR_INVALID_ARG,ESP_ERR_INVALID_STATE,ESP_ERR_NO_MEM};\n")
        (gate/'esp_log.h').write_text(notice+'#define ESP_LOGW(tag, ...) ((void)(tag))\n')
        (gate/'freertos/FreeRTOS.h').write_text(notice+'#pragma once\n#include <stddef.h>\n#define portMAX_DELAY 0\n#define pdMS_TO_TICKS(ms) (ms)\n')
        (gate/'freertos/semphr.h').write_text(notice+'''#include <pthread.h>
typedef pthread_mutex_t *SemaphoreHandle_t;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) {return &lock;}
static inline void xSemaphoreTake(SemaphoreHandle_t m,int t) {(void)t;pthread_mutex_lock(m);}
static inline void xSemaphoreGive(SemaphoreHandle_t m) {pthread_mutex_unlock(m);}
''')
        (gate/'freertos/task.h').write_text(notice+'static inline void vTaskDelay(int ticks) {(void)ticks;}\n')
        (gate/'test.c').write_text(notice+'''#include <assert.h>
#include "resource_mgr.h"
int main(void) {
 assert(resource_mgr_init()==ESP_OK);
 res_request_t request={.id=RES_DISPLAY,.owner_kind=RES_OWNER_UI};res_handle_t display,radio;
 assert(resource_acquire(&request,&display)==ESP_OK);
 assert(resource_suspend_begin()==ESP_OK);
 request.id=RES_SUBGHZ;
 assert(resource_acquire(&request,&radio)==ESP_ERR_INVALID_STATE);
 assert(resource_handle_valid(display));
 assert(resource_suspend_begin()==ESP_ERR_INVALID_STATE);
 resource_suspend_cancel();
 assert(resource_acquire(&request,&radio)==ESP_OK);
 assert(resource_suspend_begin()==ESP_ERR_INVALID_STATE);
 assert(resource_release(radio)==ESP_OK);
 assert(resource_release(display)==ESP_OK);
 request.id=RES_DISPLAY;request.owner_kind=RES_OWNER_APP;
 assert(resource_acquire(&request,&display)==ESP_OK);
 assert(resource_suspend_begin()==ESP_ERR_INVALID_STATE);
 assert(resource_release(display)==ESP_OK);
 assert(resource_suspend_begin()==ESP_OK);
 resource_suspend_cancel();
}
''')
        resource=ROOT/'firmware_p4/components/Core/resource_mgr'
        subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-std=c11','-Wall','-Wextra','-Werror',
                        '-pthread','-Wno-sign-compare','-fsanitize=address,undefined','-I',str(gate),'-I',str(resource/'include'),
                        str(gate/'test.c'),str(resource/'resource_mgr.c'),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True,timeout=30)
        print('PASS: resource admission rejects new grants and preserves active owners')
if __name__=='__main__':
    main()
