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

"""Compile the actual header lease and race GPIO/GPS style clients."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
DRIVER=ROOT/"firmware_p4/components/Drivers/gpio_header"
notice=(DRIVER/"header_pin_lease.c").read_text().split("#include",1)[0]
with tempfile.TemporaryDirectory(prefix="header-lease-") as temporary:
    work=Path(temporary)
    (work/"esp_err.h").write_text(notice+"#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n")
    (work/"esp_log.h").write_text(notice+"#define ESP_LOGE(tag,...) ((void)(tag))\n")
    (work/"test.c").write_text(notice+r'''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include "header_pin_lease.h"
static atomic_int inside;
static void *worker(void *unused) {
  (void)unused;
  for(int i=0;i<10000;i++) {
    uint32_t token=99;
    if(header_pin_lease_acquire(&token)!=ESP_OK) {assert(token==0);continue;}
    assert(atomic_fetch_add(&inside,1)==0);
    assert(header_pin_lease_release(token+1)!=ESP_OK);
    assert(atomic_fetch_sub(&inside,1)==1);
    assert(header_pin_lease_release(token)==ESP_OK);
  }
  return 0;
}
int main(void) {
 uint32_t first,second,other=99;
 assert(header_pin_lease_acquire(0)==ESP_ERR_INVALID_ARG);
 assert(header_pin_lease_acquire(&first)==ESP_OK);
 assert(header_pin_lease_acquire(&other)==ESP_ERR_INVALID_STATE && other==0);
 assert(header_pin_lease_release(0)==ESP_ERR_INVALID_ARG);
 assert(header_pin_lease_release(first)==ESP_OK);
 assert(header_pin_lease_acquire(&second)==ESP_OK && second!=first);
 assert(header_pin_lease_release(first)==ESP_ERR_INVALID_STATE);
 assert(header_pin_lease_release(second)==ESP_OK);
 pthread_t threads[4];
 for(int i=0;i<4;i++)assert(pthread_create(&threads[i],0,worker,0)==0);
 for(int i=0;i<4;i++)assert(pthread_join(threads[i],0)==0);
 assert(header_pin_lease_acquire(&first)==ESP_OK);
 assert(header_pin_lease_release(first)==ESP_OK);
 return 0;
}
''')
    subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-pthread","-I",str(work),"-I",str(DRIVER/"include"),str(DRIVER/"header_pin_lease.c"),str(work/"test.c"),"-o",str(work/"test")],check=True)
    subprocess.run([str(work/"test")],check=True)
print("Header exclusive acquisition, stale release and concurrent clients passed")
