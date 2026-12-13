// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#include "console_dispatch.h"
#include <assert.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static bool entered, release_handler;
static atomic_int calls;
static char shared_args[64];

esp_err_t __real_esp_console_run(const char *line, int *result) {
  atomic_fetch_add(&calls, 1);
  strcpy(shared_args, line);
  if (!strcmp(line, "hold original arguments")) {
    pthread_mutex_lock(&lock);
    entered = true;
    pthread_cond_signal(&ready);
    while (!release_handler) pthread_cond_wait(&ready, &lock);
    pthread_mutex_unlock(&lock);
    assert(!strcmp(shared_args, "hold original arguments"));
  }
  if (!strcmp(line, "nested")) {
    int untouched = 71;
    assert(__wrap_esp_console_run("must not run", &untouched) == ESP_ERR_TIMEOUT);
    assert(untouched == 71);
    assert(!strcmp(shared_args, "nested"));
  }
  if (!strcmp(line, "invalid")) return ESP_ERR_INVALID_ARG;
  *result = 19;
  return ESP_OK;
}

static void *owner(void *unused) {
  (void)unused;
  int result = 0;
  assert(__wrap_esp_console_run("hold original arguments", &result) == ESP_OK);
  assert(result == 19);
  return NULL;
}

int main(void) {
  pthread_t worker;
  assert(!pthread_create(&worker, NULL, owner, NULL));
  pthread_mutex_lock(&lock);
  while (!entered) pthread_cond_wait(&ready, &lock);
  pthread_mutex_unlock(&lock);
  for (int i = 0; i < 1000; ++i) {
    int untouched = 71;
    assert(__wrap_esp_console_run("overwrite arguments", &untouched) == ESP_ERR_TIMEOUT);
    assert(untouched == 71);
  }
  assert(atomic_load(&calls) == 1);
  pthread_mutex_lock(&lock);
  release_handler = true;
  pthread_cond_signal(&ready);
  pthread_mutex_unlock(&lock);
  assert(!pthread_join(worker, NULL));
  int result = 0;
  assert(__wrap_esp_console_run("nested", &result) == ESP_OK);
  assert(__wrap_esp_console_run("invalid", &result) == ESP_ERR_INVALID_ARG);
  assert(__wrap_esp_console_run("reentry", &result) == ESP_OK);
  assert(atomic_load(&calls) == 4);
  puts("console dispatch: concurrent rejection, argument integrity, recursive rejection, error release and reentry passed");
}
