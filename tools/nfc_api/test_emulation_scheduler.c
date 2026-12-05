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

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t TickType_t;
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define TEST_STEPS 128U
#define TEST_IDLE_PERIOD_MS 10U
#ifndef TEST_TICK_MS
#define TEST_TICK_MS 1U
#endif
#define pdMS_TO_TICKS(ms) ((ms) / TEST_TICK_MS)

static TickType_t s_tick;
static unsigned s_steps, s_stop_after, s_fail_after;
static unsigned s_delays, s_yields, s_without_delay, s_max_without_delay;

static TickType_t xTaskGetTickCount(void) { return s_tick; }
static void vTaskDelay(TickType_t ticks) {
  assert(ticks > 0);
  ++s_delays;
  s_tick += ticks;
  s_without_delay = 0;
}
static void taskYIELD(void) {
  // FreeRTOS yield does not block the ready worker or allow lower-priority idle to run.
  ++s_yields;
}
static bool cancel_requested(void) { return s_steps >= s_stop_after; }
static void t4t_emu_run_step(void) {
  ++s_tick;
  ++s_steps;
  ++s_without_delay;
  if (s_without_delay > s_max_without_delay)
    s_max_without_delay = s_without_delay;
}
static bool t4t_emu_has_error(void) { return s_fail_after != 0 && s_steps >= s_fail_after; }
static void felica_emu_run_step(void) { t4t_emu_run_step(); }
static esp_err_t felica_emu_error(void) { return t4t_emu_has_error() ? ESP_FAIL : ESP_OK; }

/* PRODUCTION */

static bool test_loop(esp_err_t (*operation)(void), const char *name, TickType_t initial) {
  s_tick = initial;
  s_steps = s_delays = s_yields = s_without_delay = s_max_without_delay = 0;
  s_stop_after = TEST_STEPS;
  s_fail_after = 0;
  assert(operation() == ESP_OK && s_steps == TEST_STEPS);
  unsigned bound = (TEST_IDLE_PERIOD_MS + TEST_TICK_MS - 1U) / TEST_TICK_MS;
  bool passed = s_delays > 0 && s_max_without_delay <= bound;
  printf("%s: %s tick_ms=%u initial=%u steps=%u idle_opportunities=%u max_busy_ticks=%u bound=%u\n",
         passed ? "PASS" : "FAIL", name, TEST_TICK_MS, initial, s_steps, s_delays,
         s_max_without_delay, bound);
  s_steps = 0;
  s_stop_after = 0;
  assert(operation() == ESP_OK && s_steps == 0);
  s_steps = 0;
  s_stop_after = TEST_STEPS;
  s_fail_after = 5;
  assert(operation() == ESP_FAIL && s_steps == 5);
  return passed;
}

int main(void) {
  struct { const char *name; esp_err_t (*operation)(void); } cases[] = {
      {"DESFire", run_emulate_desfire}, {"Type4", run_emulate_t4t},
      {"NTAG4xx", run_emulate_ntag4xx}, {"FeliCa", run_emulate_felica}};
  unsigned failures = 0;
  for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    failures += !test_loop(cases[i].operation, cases[i].name, 0);
    failures += !test_loop(cases[i].operation, cases[i].name, UINT32_MAX - 5U);
  }
  return failures != 0;
}
