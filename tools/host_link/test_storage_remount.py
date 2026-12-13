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

"""Exercise the production remount function against lifecycle and I/O failures."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/"firmware_p4/components/Service/storage_vfs/vfs_sdcard.c").read_text()
start=source.index("esp_err_t vfs_sdcard_remount(void)")
end=source.index("\nesp_err_t vfs_sdcard_deinit",start)
function=source[start:end]
stubs=r"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 259
#define VFS_MOUNT_POINT "/sdcard"
static struct {bool mounted;} s_sdcard;
static bool held,busy;
static int releases,suspends,deinits,inits,suspend_error,deinit_error,init_error;
bool vfs_sdcard_try_acquire(void){if(busy)return false;assert(!held);held=true;return true;}
void vfs_sdcard_release(void){assert(held);held=false;releases++;}
int esp_vfs_fat_suspend(const char *path){assert(held&&s_sdcard.mounted&&!strcmp(path,"/sdcard"));suspends++;return suspend_error;}
int deinit_card(void){assert(held);deinits++;s_sdcard.mounted=false;return deinit_error;}
int init_card(void){assert(held&&!s_sdcard.mounted);inits++;s_sdcard.mounted=init_error==0;return init_error;}
"""
tests=r"""
int main(void){
 busy=true;assert(vfs_sdcard_remount()==259&&releases==0);busy=false;
 s_sdcard.mounted=true;suspend_error=259;assert(vfs_sdcard_remount()==259&&s_sdcard.mounted&&deinits==0&&inits==0&&!held);
 suspend_error=0;deinit_error=257;assert(vfs_sdcard_remount()==257&&inits==0&&!held);
 deinit_error=0;init_error=258;assert(vfs_sdcard_remount()==258&&inits==1&&!s_sdcard.mounted&&!held);
 init_error=0;assert(vfs_sdcard_remount()==0&&s_sdcard.mounted&&inits==2&&!held);
 assert(vfs_sdcard_remount()==0&&s_sdcard.mounted&&inits==3&&deinits==2&&releases==5&&!held);
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-remount-") as directory:
    path=Path(directory);(path/"test.c").write_text(stubs+function+tests)
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined",str(path/"test.c"),"-o",str(path/"test")],check=True)
    subprocess.run([str(path/"test")],check=True,timeout=10)
print("Remount: busy/open-file refusal, failure propagation and uninterrupted lifecycle lease passed.")
