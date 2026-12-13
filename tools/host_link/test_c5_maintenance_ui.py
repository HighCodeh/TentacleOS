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


"""Exercise the native C5 maintenance mailbox using production functions."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "firmware_p4/components/Applications/ui/screens/settings/c5_status_ui.c"


def extract(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    end, depth = opening + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    source = SOURCE.read_text()
    signatures = ["static void c5_op_task(", "static void completion_poll(",
                  "void ui_c5_status_close(", "static esp_err_t start_operation(int operation) {"]
    production = "\n".join(extract(source, item) for item in signatures)
    fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int lv_timer_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 259
#define ESP_ERR_NO_MEM 257
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define C5_RELINK_ATTEMPTS 10
#define C5_RELINK_DELAY_MS 500
#define C5_OP_TASK_STACK 4096
#define SYS_PRIO_SERVICE_HI 5
#define SYS_CORE_RADIO 0
#define NOTIFY_WARNING 1
#define ESP_LOGE(...) ((void)0)
enum { ACT_CONSOLE, ACT_SYNC, ACT_REBOOT, ACT_DOWNLOAD };
static bool s_is_busy;
static int s_pending = -1;
static lv_timer_t timer;
static lv_timer_t *s_completion_timer;
static atomic_bool s_worker_running, s_worker_done, s_cancel_worker;
static esp_err_t s_worker_result;
static int sync_calls, reboot_calls, download_calls, completion_calls, delete_calls;
static int create_result = pdPASS, sync_result = ESP_OK;
static bool cancel_on_delay;
static void (*worker)(void *);
static void *worker_arg;
static void ui_c5_status_close(void);
static int c5_flasher_sync(void) { sync_calls++; return sync_result; }
static int c5_flasher_reboot(void) { reboot_calls++; return ESP_OK; }
static int c5_flasher_enter_download(void) { download_calls++; return ESP_OK; }
static void spi_bridge_set_alive(bool alive) { (void)alive; }
static void vTaskDelay(int delay) { (void)delay; if(cancel_on_delay) ui_c5_status_close(); }
static void vTaskDelete(void *task) { (void)task; }
static void lv_timer_delete(lv_timer_t *value) { assert(value == &timer); delete_calls++; }
static void notify(int type, const char *message) { (void)type; (void)message; }
static void c5_op_done(void *result) {
  assert(!atomic_load(&s_worker_running));
  assert((int)(intptr_t)result == s_worker_result);
  completion_calls++; s_is_busy = false; s_pending = -1;
}
static int xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, int stack,
    void *arg, int priority, void *handle, int core) {
  (void)name; (void)stack; (void)priority; (void)handle; (void)core;
  assert(s_is_busy && atomic_load(&s_worker_running));
  assert(!atomic_load(&s_worker_done));
  worker = fn; worker_arg = arg; return create_result;
}
"""
    cases = r"""
int main(void) {
  assert(start_operation(ACT_SYNC) == ESP_ERR_INVALID_STATE);
  s_completion_timer = &timer;
  create_result = 0;
  assert(start_operation(ACT_SYNC) == ESP_ERR_NO_MEM);
  assert(!s_is_busy && !atomic_load(&s_worker_running) && s_pending == -1);
  create_result = pdPASS;
  assert(start_operation(ACT_SYNC) == ESP_OK);
  assert(start_operation(ACT_DOWNLOAD) == ESP_ERR_INVALID_STATE);
  completion_poll(NULL); assert(completion_calls == 0);
  worker(worker_arg);
  assert(sync_calls == 1 && s_is_busy);
  completion_poll(NULL); completion_poll(NULL);
  assert(completion_calls == 1 && !s_is_busy);

  assert(start_operation(ACT_DOWNLOAD) == ESP_OK);
  ui_c5_status_close(); ui_c5_status_close();
  assert(delete_calls == 1 && s_completion_timer == NULL);
  worker(worker_arg); assert(download_calls == 1);
  assert(start_operation(ACT_SYNC) == ESP_ERR_INVALID_STATE);
  s_completion_timer = &timer;
  completion_poll(NULL);
  assert(completion_calls == 2 && !s_is_busy);

  cancel_on_delay = true;
  assert(start_operation(ACT_REBOOT) == ESP_OK);
  worker(worker_arg);
  assert(reboot_calls == 1 && sync_calls == 1);
  assert(s_worker_result == ESP_ERR_INVALID_STATE);
  s_completion_timer = &timer;
  completion_poll(NULL);
  cancel_on_delay = false;

  sync_result = ESP_FAIL;
  assert(start_operation(ACT_REBOOT) == ESP_OK);
  worker(worker_arg);
  assert(sync_calls == 1 + C5_RELINK_ATTEMPTS);
  assert(s_worker_result == ESP_FAIL);
  completion_poll(NULL);
  sync_result = ESP_OK;
  assert(start_operation(ACT_REBOOT) == ESP_OK);
  worker(worker_arg); completion_poll(NULL);
  assert(s_worker_result == ESP_OK && !s_is_busy);

  /* Completion cannot be consumed before the producer releases ownership. */
  atomic_store(&s_worker_running, true);
  atomic_store(&s_worker_done, true);
  int before = completion_calls;
  completion_poll(NULL);
  assert(completion_calls == before && atomic_load(&s_worker_done));
  atomic_store(&s_worker_running, false);
  completion_poll(NULL);
  assert(completion_calls == before + 1);
  return 0;
}
"""
    with tempfile.TemporaryDirectory(prefix="highboy-c5-ui-") as tmp:
        c_file = Path(tmp) / "test.c"
        binary = Path(tmp) / "test"
        c_file.write_text(fixture + production + cases)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-fsanitize=address,undefined", str(c_file),
                        "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    print("C5 maintenance UI lifecycle tests passed")


if __name__ == "__main__":
    main()
