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

"""Production recording buffer retirement, including concurrent final release."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
SERVICE = ROOT / "firmware_p4/components/Service/media_player"
HARNESS = r"""
#undef free
#include <stdlib.h>
#include <assert.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sched.h>
#include "mic_recording_buffer.h"
#include "mic_recording_codec.h"
#include "esp_heap_caps.h"
static atomic_int allocations, frees;
static int fail_at;
static atomic_bool go;
void *heap_caps_calloc(size_t count,size_t size,unsigned caps) {
 assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
 if(atomic_fetch_add(&allocations,1)+1==fail_at)return NULL;
 return calloc(count,size);
}
void *heap_caps_malloc(size_t size,unsigned caps) {
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)&&size==160000);
 if(atomic_fetch_add(&allocations,1)+1==fail_at)return NULL;
 return malloc(size);
}
void test_free(void *pointer) { if(pointer)atomic_fetch_add(&frees,1);free(pointer); }
static void *release_worker(void *arg) { while(!atomic_load(&go))sched_yield();mic_recording_buffer_release(arg);return NULL; }
static void *retire_worker(void *arg) { while(!atomic_load(&go))sched_yield();mic_recording_buffer_retire(arg);return NULL; }
int main(void) {
 mic_recording_buffer_t *buffer=(void*)1;
 assert(mic_recording_buffer_create(NULL)==ESP_ERR_INVALID_ARG);
 fail_at=1;assert(mic_recording_buffer_create(&buffer)==ESP_ERR_NO_MEM&&buffer==NULL);assert(frees==0);
 allocations=0;fail_at=2;assert(mic_recording_buffer_create(&buffer)==ESP_ERR_NO_MEM&&buffer==NULL);assert(frees==1);
 allocations=frees=0;fail_at=0;
 assert(mic_recording_buffer_create(&buffer)==ESP_OK);assert(mic_recording_buffer_acquire(buffer)==ESP_OK);
 assert(mic_recording_buffer_acquire(buffer)==ESP_ERR_INVALID_STATE);
 assert(mic_recording_buffer_set_count(buffer,80001)==ESP_ERR_INVALID_ARG);
 assert(mic_recording_buffer_set_count(buffer,100)==ESP_OK&&mic_recording_buffer_count(buffer)==100);
 mic_recording_buffer_samples(buffer)[0]=42;
 mic_recording_buffer_retire(buffer);assert(mic_recording_buffer_is_retired(buffer)&&frees==0);
 assert(mic_recording_buffer_acquire(buffer)==ESP_ERR_INVALID_STATE);
 assert(mic_recording_buffer_samples(buffer)[0]==42);mic_recording_buffer_release(buffer);assert(frees==2);
 for(int i=0;i<100;i++) {
  assert(mic_recording_buffer_create(&buffer)==ESP_OK);assert(mic_recording_buffer_acquire(buffer)==ESP_OK);
  mic_recording_buffer_release(buffer);assert(mic_recording_buffer_acquire(buffer)==ESP_OK);mic_recording_buffer_release(buffer);mic_recording_buffer_retire(buffer);
 }
 for(int i=0;i<1000;i++) {
  assert(mic_recording_buffer_create(&buffer)==ESP_OK);assert(mic_recording_buffer_acquire(buffer)==ESP_OK);
  go=false;pthread_t a,b;assert(!pthread_create(&a,NULL,release_worker,buffer));assert(!pthread_create(&b,NULL,retire_worker,buffer));go=true;
  assert(!pthread_join(a,NULL));assert(!pthread_join(b,NULL));
 }
 assert(allocations==frees);
 return 0;
}
"""
with tempfile.TemporaryDirectory(prefix="highboy-rec-buffer-") as directory:
    tmp = Path(directory)
    (tmp / "esp_err.h").write_text("#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_INVALID_ARG 1\n#define ESP_ERR_INVALID_STATE 2\n#define ESP_ERR_NO_MEM 3\n")
    (tmp / "esp_log.h").write_text("#define ESP_LOGE(tag, ...) ((void)(tag))\n")
    (tmp / "esp_heap_caps.h").write_text("#include <stddef.h>\n#define MALLOC_CAP_INTERNAL 1\n#define MALLOC_CAP_SPIRAM 2\n#define MALLOC_CAP_8BIT 4\nvoid *heap_caps_calloc(size_t,size_t,unsigned);\nvoid *heap_caps_malloc(size_t,unsigned);\nvoid test_free(void *);\n")
    (tmp / "test.c").write_text(HARNESS)
    binary = tmp / "test"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-pthread", "-Dfree=test_free", "-I"+str(tmp), "-I"+str(SERVICE / "include"), str(SERVICE / "mic_recording_buffer.c"), str(tmp / "test.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("Recorder buffer PSRAM policy, allocation failure, leases and 1000 retirement races passed (ASan/UBSan).")
