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

"""Run the production Host Link registry with pthread concurrency and UBSan."""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/host_link"
NOTICE = (SERVICE / "host_link_dispatch.c").read_text().split("#include")[0]


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    with tempfile.TemporaryDirectory(prefix="highboy-dispatch-") as temporary:
        directory = Path(temporary)
        (directory / "freertos").mkdir()
        headers = {
            "esp_err.h": """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
""",
            "esp_log.h": """#pragma once
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
""",
            "freertos/FreeRTOS.h": """#pragma once
#include <stddef.h>
#include <stdint.h>
#define portMAX_DELAY UINT32_MAX
""",
            "freertos/semphr.h": """#pragma once
#include <pthread.h>
typedef pthread_mutex_t *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
void vSemaphoreDelete(SemaphoreHandle_t mutex);
#define xSemaphoreTake(mutex, timeout) ((void)(timeout), pthread_mutex_lock(mutex))
#define xSemaphoreGive(mutex) pthread_mutex_unlock(mutex)
""",
            "freertos/task.h": """#pragma once
void vTaskDelay(unsigned ticks);
""",
            "spi_protocol.h": """#pragma once
#define SPI_STATUS_OK 0
#define SPI_STATUS_ERROR 2
#define SPI_STATUS_INVALID_ARG 4
""",
        }
        for name, body in headers.items():
            (directory / name).write_text(NOTICE + body)
        source = directory / "test.c"
        runtime = ROOT / "firmware_p4/components/Service/app_runtime"
        context = (runtime / "tos_app_ctx.c").read_text()
        api = (runtime / "tos_api.c").read_text()
        production = "\n".join(function(context, signature) for signature in (
            "void tos_app_regs_record_hostlink(", "bool tos_app_regs_has_hostlink(",
            "void tos_app_regs_forget_hostlink(", "void tos_app_regs_teardown("))
        production += "\n" + "\n".join(function(api, signature) for signature in (
            "static esp_err_t api_host_link_register(", "static esp_err_t api_host_link_unregister("))
        test = (ROOT / "tools/host_link/tests/test_dispatch_lifetime.c").read_text()
        source.write_text(NOTICE + '#include "' + str(SERVICE / "host_link_dispatch.c") +
                          '"\n' + test.replace("/* APP_BOOKKEEPING */", production))
        binary = directory / "test"
        command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                   "-Werror", "-pthread", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                   "-I", str(directory), "-I", str(SERVICE / "include"), "-I", str(runtime / "include"),
                   str(source), "-o", str(binary)]
        subprocess.run(command, check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=30)


if __name__ == "__main__":
    main()
