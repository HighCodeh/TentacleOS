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

"""Production RMT driver with explicit SDK/DMA callbacks and failure injection."""
import os
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
DRIVER=ROOT/'firmware_p4/components/Drivers/lf_rfid'
NOTICE=(DRIVER/'lf_rfid_rmt.c').read_text().split('#include',1)[0]
with tempfile.TemporaryDirectory(prefix='rfid-rmt-') as directory:
 tmp=Path(directory)
 for folder in ('driver','freertos'): (tmp/folder).mkdir()
 errors=['ESP_OK','ESP_FAIL','ESP_ERR_INVALID_ARG','ESP_ERR_INVALID_STATE','ESP_ERR_NO_MEM','ESP_ERR_INVALID_SIZE','ESP_ERR_INVALID_RESPONSE','ESP_ERR_NOT_FINISHED','ESP_ERR_NOT_SUPPORTED']
 (tmp/'esp_err.h').write_text(NOTICE+'#pragma once\ntypedef int esp_err_t;\nconst char *esp_err_to_name(int);\n'+''.join(f'#define {n} {i}\n' for i,n in enumerate(errors)))
 headers={
 'esp_log.h':'#define ESP_LOGE(tag,...) ((void)(tag))\n',
 'esp_heap_caps.h':'#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1U\n#define MALLOC_CAP_8BIT 2U\nvoid *heap_caps_aligned_alloc(size_t,size_t,unsigned);\nvoid *heap_caps_malloc(size_t,unsigned);\n',
 'freertos/FreeRTOS.h':'#pragma once\n#define portMUX_TYPE int\n#define portMUX_INITIALIZER_UNLOCKED 0\n#define portENTER_CRITICAL(p) ((void)(p))\n#define portEXIT_CRITICAL(p) ((void)(p))\n#define portENTER_CRITICAL_ISR(p) ((void)(p))\n#define portEXIT_CRITICAL_ISR(p) ((void)(p))\n',
 'freertos/task.h':'typedef void *TaskHandle_t;\nTaskHandle_t xTaskGetCurrentTaskHandle(void);\n',
 'rf_frontend.h':'#define RF_FRONTEND_LF_125KHZ 1\nbool rf_frontend_is_lf_shutting_down(void);\nbool rf_frontend_can_access(int);\nint rf_frontend_claim(int);\nvoid rf_frontend_release(int);\n',
 'driver/gpio.h':'#pragma once\ntypedef int gpio_num_t;\n#define GPIO_MODE_OUTPUT 1\n#define GPIO_PULLDOWN_ONLY 2\nint gpio_set_level(int,int);\nint gpio_reset_pin(int);\nint gpio_set_pull_mode(int,int);\nint gpio_set_direction(int,int);\n',
 'driver/rmt_rx.h':'#include "rmt_fake.h"\n', 'driver/rmt_tx.h':'#include "rmt_fake.h"\n',
 }
 for name,data in headers.items():(tmp/name).write_text(NOTICE+data)
 (tmp/'rmt_fake.h').write_text((ROOT/'tools/highboy/tests/rfid_rmt_fake.h').read_text())
 source=tmp/'test.c';source.write_text((ROOT/'tools/highboy/tests/rfid_rmt_test.c').read_text().replace('/* PRODUCTION */',(DRIVER/'lf_rfid_rmt.c').read_text()))
 subprocess.run([os.environ.get('CC','cc'),'-std=c11','-D_DEFAULT_SOURCE','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(tmp),'-I',str(DRIVER),'-I',str(DRIVER/'include'),'-I',str(DRIVER.parent/'pins/include'),str(source),'-o',str(tmp/'test')],check=True,timeout=60)
 subprocess.run([str(tmp/'test')],check=True,timeout=30)
