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

"""Run both real asset mount initializers against migration failure fixtures."""
from pathlib import Path
import subprocess
import tempfile
from test_online import extract
ROOT = Path(__file__).resolve().parents[2]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int ota_recovery_state_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_FOUND 0x105
#define OTA_RECOVERY_TESTING 3
#define ASSETS_MOUNT_POINT "/assets"
#define ASSETS_PARTITION_LABEL "assets"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
typedef struct {const char *base_path,*partition_label;bool format_if_mount_failed,dont_mount;} esp_vfs_littlefs_conf_t;
static bool s_is_initialized,formatted;
static int state,read_error,mount_error,info_error,mounts,restarts,unmounts;
static int ota_migration_recovery_state(int *out) {*out=state;return read_error;}
static int esp_vfs_littlefs_register(const esp_vfs_littlefs_conf_t *config) {mounts++;formatted=config->format_if_mount_failed;return mount_error;}
static int esp_littlefs_info(const char *label,size_t *total,size_t *used) {(void)label;*total=1;*used=1;return info_error;}
static void esp_vfs_littlefs_unregister(const char *label) {(void)label;unmounts++;}
static void esp_restart(void) {restarts++;}
static void storage_assets_list_files(void) {}
/* INIT */
int main(void) {
  mount_error=ESP_FAIL;
  assert(storage_assets_init()==ESP_FAIL && formatted && restarts==0);
  state=OTA_RECOVERY_TESTING;
  assert(storage_assets_init()==ESP_FAIL && !formatted && restarts==1);
  mount_error=ESP_OK;info_error=ESP_FAIL;
  assert(storage_assets_init()==ESP_FAIL && !formatted && restarts==2 && unmounts==1);
  info_error=ESP_OK;
  assert(storage_assets_init()==ESP_OK && s_is_initialized && !formatted);
  int count=mounts;assert(storage_assets_init()==ESP_OK && mounts==count);
  s_is_initialized=false;read_error=ESP_FAIL;
  assert(storage_assets_init()==ESP_FAIL && mounts==count);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-assets-migration-") as directory:
    folder = Path(directory)
    for chip in ("p4", "c5"):
        source = (ROOT / f"firmware_{chip}/components/Service/storage_assets/storage_assets.c").read_text()
        code = source.split("#include", 1)[0] + fixture.replace("/* INIT */", extract(source, "esp_err_t storage_assets_init("))
        (folder / "test.c").write_text(code)
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        str(folder / "test.c"), "-o", str(folder / "test")], check=True)
        subprocess.run([str(folder / "test")], check=True)
print("PASS: P4/C5 migration mount failures never format preserved assets and request rollback")
