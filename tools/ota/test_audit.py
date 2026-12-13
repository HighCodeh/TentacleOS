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

"""Exercise the production SD audit with native file I/O and mocked OTA metadata."""
import json
from pathlib import Path
import subprocess
import tempfile
from types import SimpleNamespace
from unittest.mock import patch
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/highboy'))
import flash_session


def main():
    production = ROOT / 'firmware_p4/components/Service/ota'
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        directory = base / 'update'
        header = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int ota_recovery_state_t;
#define OTA_RECOVERY_RESTORED 1
static esp_err_t ota_migration_recovery_state(ota_recovery_state_t *s) {*s=0;return 0;}
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_TIMEOUT 3
#define ESP_ERR_NOT_FOUND 4
#define ESP_LOGW(tag, ...) ((void)(tag))
typedef int StaticSemaphore_t;
typedef int *SemaphoreHandle_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
static SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *p) {return p;}
static int xSemaphoreTake(SemaphoreHandle_t p,int t) {(void)p;(void)t;return 1;}
static void xSemaphoreGive(SemaphoreHandle_t p) {(void)p;}
typedef struct { uint32_t address; char label[16]; } esp_partition_t;
typedef enum {ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID, ESP_OTA_IMG_ABORTED,
 ESP_OTA_IMG_INVALID, ESP_OTA_IMG_UNDEFINED} esp_ota_img_states_t;
static bool mounted = true;
static bool aborted = false;
static esp_partition_t running = {0x620000,"ota_1"}, other = {0x20000,"ota_0"};
typedef struct {uint8_t app_elf_sha256[32];} esp_app_desc_t;
static esp_app_desc_t app = {{0x42}};
static bool vfs_sdcard_is_mounted(void) {return mounted;}
static const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
static const esp_partition_t *esp_ota_get_boot_partition(void) {return &running;}
static const esp_partition_t *esp_ota_get_next_update_partition(const void *p) {(void)p;return &other;}
static esp_err_t esp_ota_get_state_partition(const esp_partition_t *p,esp_ota_img_states_t *s) {
 *s = p == &other && aborted ? ESP_OTA_IMG_ABORTED : ESP_OTA_IMG_VALID;return ESP_OK;
}
static const esp_app_desc_t *esp_app_get_description(void) {return &app;}
static int64_t esp_timer_get_time(void) {return 1234000;}
"""
        source = production.joinpath('ota_audit.c').read_text()
        source = '\n'.join(line for line in source.splitlines()
                           if not line.startswith('#include "'))
        source = source.replace('/sdcard/update', str(directory))
        path = directory / 'ota-history.jsonl'
        prefix = f'#define OTA_AUDIT_PATH "{path}"\n'
        main_c = r"""
#include <assert.h>
int main(void) {
  assert(ota_audit_record(NULL,"p4","x",0,"") == ESP_ERR_INVALID_ARG);
  mounted = false;
  assert(ota_audit_record("cable","p4","x",0,"") == ESP_ERR_INVALID_STATE);
  mounted = true;
  assert(ota_audit_record("wifi","p4","test",0,"quote\" slash\\ newline\n") == ESP_OK);
  ota_audit_boot();
  aborted = true;
  ota_audit_boot();
  FILE *f = fopen(OTA_AUDIT_PATH,"rb"); assert(f);
  FILE *copy = fopen("saved.jsonl","wb"); assert(copy);
  int c; while ((c=fgetc(f)) != EOF) fputc(c,copy);
  fclose(f); fclose(copy);
  f = fopen(OTA_AUDIT_PATH,"ab"); assert(f);
  for (size_t i=0; i<AUDIT_MAX_BYTES; i++) fputc(' ',f);
  fclose(f);
  assert(ota_audit_record("cable","c5","host_write_verified",0,"expected hash") == ESP_OK);
  assert(unlink(OTA_AUDIT_PATH) == 0);
  assert(mkdir(OTA_AUDIT_PATH,0775) == 0);
  assert(ota_audit_record("wifi","p4","failure",0,"") == ESP_FAIL);
  assert(rmdir(OTA_AUDIT_PATH) == 0);
  assert(ota_audit_record("wifi","p4","recovered",0,"") == ESP_OK);
  return 0;
}
"""
        unit = base / 'audit.c'
        unit.write_text(prefix + header + source + main_c)
        subprocess.run(['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L',
                        '-fsanitize=address,undefined', str(unit), '-o', str(base/'audit')], check=True)
        subprocess.run([str(base/'audit')], cwd=base, check=True)
        entries = [json.loads(line) for line in (base/'saved.jsonl').read_text().splitlines()]
        assert entries[0]['detail'] == 'quote" slash\\ newline '
        assert entries[0]['p4_running'] == 0x620000
        assert entries[0]['p4_elf_sha256'] == '42' + '00'*31
        assert [e['event'] for e in entries] == ['test','boot_observed','boot_observed','rollback_state_observed']
        assert 'earlier attempt' in entries[-1]['detail']
        assert (directory/'ota-history.previous.jsonl').exists()
        assert json.loads(path.read_text())['event'] == 'recovered'
    args = SimpleNamespace(check=False, target='c5', port='/dev/c5', control_port='/dev/p4',mode='app')
    image = bytes(176) + bytes(range(32))
    with patch.object(flash_session, 'request_console_command', return_value=True) as command:
        flash_session.record_ota_audit(args,image,'verified')
        command.assert_called_once_with('/dev/p4', f'ota-log c5 verified {bytes(range(32)).hex()} app', b'OTA audit saved')
        args.check=True
        flash_session.record_ota_audit(args,image,'prepare')
        assert command.call_count == 1
    print('PASS: audit JSON, running SHA, retained rollback, rotation, SD failures and cable routing')


if __name__ == '__main__':
    main()
