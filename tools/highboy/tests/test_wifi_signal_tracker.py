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

"""Verify production temporal RSSI tracking, median, history gaps and cue hysteresis."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SERVICE = ROOT / "firmware_p4/components/Service/wifi"

TEST = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wifi_signal_tracker.h"
static wifi_signal_tracker_t tracker;
static wifi_signal_reading_t reading;
static void clear(void) { memset(&tracker, 0, sizeof(tracker)); wifi_signal_tracker_init(&tracker); }
static void push(int8_t rssi, uint32_t ms) { wifi_signal_tracker_push(&tracker, rssi, ms); }
static void read_at(uint32_t ms) { wifi_signal_tracker_read(&tracker, ms, &reading); }
static void check_empty_history(void) {
  for (unsigned i = 0; i < WIFI_SIGNAL_HISTORY_COUNT; ++i) assert(!reading.history_valid[i]);
}
static int compare_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
// Independent chronological ledger: oldest entry is physically removed, with qsort as oracle.
static wifi_signal_sample_t ledger[WIFI_SIGNAL_TRACKER_CAPACITY];
static unsigned ledger_count;
static uint32_t ledger_start;
static void oracle_push(int8_t rssi, uint32_t ms) {
  if (ledger_count && ms - ledger_start < WIFI_SIGNAL_SAMPLE_INTERVAL_MS) {
    wifi_signal_sample_t *last = &ledger[ledger_count - 1];
    last->ms = ms; last->rssi = rssi;
    if (rssi > last->peak_rssi) last->peak_rssi = rssi;
  } else {
    if (ledger_count == WIFI_SIGNAL_TRACKER_CAPACITY) {
      memmove(ledger, ledger + 1, (WIFI_SIGNAL_TRACKER_CAPACITY - 1) * sizeof(ledger[0]));
      ledger_count--;
    }
    ledger[ledger_count++] = (wifi_signal_sample_t){.ms=ms,.rssi=rssi,.peak_rssi=rssi};
    ledger_start = ms;
  }
}
static void oracle_check(uint32_t now) {
  read_at(now); assert(ledger_count);
  const wifi_signal_sample_t *last = &ledger[ledger_count - 1];
  assert(reading.age_ms == now - last->ms && reading.raw_rssi == last->rssi);
  assert(reading.valid == (reading.age_ms < WIFI_SIGNAL_STALE_MS));
  int values[WIFI_SIGNAL_TRACKER_CAPACITY]; unsigned count = 0; uint32_t span = 0;
  for (unsigned pass = 0; pass < 2; ++pass) {
    count = 0; span = 0; unsigned window = pass ? 1000 : 500;
    for (unsigned i = 0; i < ledger_count; ++i) {
      uint32_t age = last->ms - ledger[i].ms;
      if (age <= window) { values[count++] = ledger[i].rssi; if (age > span) span = age; }
    }
    if (count >= 5) break;
  }
  qsort(values, count, sizeof(values[0]), compare_int);
  int median = values[count / 2];
  if (!(count & 1)) {
    int sum = values[count / 2 - 1] + values[count / 2];
    median = sum < 0 ? -((-sum + 1) / 2) : (sum + 1) / 2;
  }
  assert(reading.rssi == median && reading.sample_count == count);
  assert(reading.stable == (reading.valid && count >= 3 && span >= 200));
  for (unsigned bin = 0; bin < WIFI_SIGNAL_HISTORY_COUNT; ++bin) {
    bool valid = false; int peak = INT8_MIN;
    for (unsigned i = 0; i < ledger_count; ++i) {
      uint32_t age = now - ledger[i].ms;
      uint32_t from = (WIFI_SIGNAL_HISTORY_COUNT - 1 - bin) * WIFI_SIGNAL_HISTORY_BIN_MS;
      if (age >= from && age < from + WIFI_SIGNAL_HISTORY_BIN_MS) {
        valid = true; if (ledger[i].peak_rssi > peak) peak = ledger[i].peak_rssi;
      }
    }
    assert(reading.history_valid[bin] == valid);
    if (valid) assert(reading.history[bin] == peak);
  }
}
int main(void) {
  assert(sizeof(wifi_signal_sample_t) == 8);
  clear(); read_at(0); assert(!reading.valid && !reading.stable && !reading.sample_count);
  assert(reading.age_ms == UINT32_MAX); check_empty_history();
  wifi_signal_tracker_init(NULL); wifi_signal_tracker_reset(NULL);
  wifi_signal_tracker_push(NULL, -60, 0); wifi_signal_tracker_read(NULL, 0, &reading);
  assert(!reading.valid); wifi_signal_tracker_read(&tracker, 0, NULL);

  push(-70, 0); read_at(0);
  assert(reading.valid && !reading.stable && reading.rssi == -70 && reading.raw_rssi == -70);
  assert(reading.age_ms == 0 && reading.sample_count == 1 && reading.history_valid[15]);
  read_at(2999); assert(reading.valid && reading.rssi == -70 && reading.age_ms == 2999);
  read_at(3000); assert(!reading.valid && !reading.stable && reading.age_ms == 3000);
  read_at(3200); check_empty_history();

  clear(); const int8_t levels[] = {-60,-61,-4,-59,-62};
  for (unsigned i=0;i<5;++i) push(levels[i], i*100);
  read_at(400); assert(reading.valid && reading.stable && reading.rssi == -60 && reading.sample_count == 5);
  wifi_signal_tracker_t before = tracker;
  read_at(1100); assert(reading.rssi == -60 && reading.age_ms == 700 && reading.sample_count == 5);
  assert(memcmp(&before, &tracker, sizeof(tracker)) == 0);
  read_at(3399); assert(reading.valid && reading.rssi == -60);
  read_at(3400); assert(!reading.valid && !reading.stable);

  clear(); push(-61,0); push(-60,200); read_at(200); assert(reading.rssi == -61 && !reading.stable);
  clear(); push(4,0); push(5,200); read_at(200); assert(reading.rssi == 5);
  clear(); push(-80,0); push(-60,600); push(-40,1000); read_at(1000);
  assert(reading.rssi == -60 && reading.sample_count == 3 && reading.stable);
  clear(); push(-120,0);
  for(unsigned i=0;i<6;++i) push(-60,500+i*100);
  read_at(1000); assert(reading.rssi == -60 && reading.sample_count == 6);
  clear(); push(-60,100); push(-60,200); push(-60,300); read_at(300); assert(reading.stable);
  clear(); push(-60,101); push(-60,200); push(-60,300); read_at(300); assert(!reading.stable);

  clear(); push(-10,0); push(-100,32); push(-70,1000); push(-40,2968);
  push(-60,3001); push(-20,3100); push(-25,3200); read_at(3200);
  for(unsigned i=0;i<16;++i) assert(reading.history_valid[i] == (i==0 || i==4 || i==14 || i==15));
  assert(reading.history[0] == -100 && reading.history[4] == -70 && reading.history[14] == -40);
  assert(reading.history[15] == -20 && reading.raw_rssi == -25);

  // Packet bursts keep real last age and peak without displacing a whole second.
  clear();
  for(unsigned i=0;i<10000;++i) push(i==5000 ? -4 : -70, i/100);
  read_at(100); assert(tracker.count == 4 && reading.sample_count == 4);
  assert(reading.age_ms == 1 && reading.rssi == -70 && reading.raw_rssi == -70 && !reading.stable);
  assert(reading.history[15] == -4);
  uint32_t bucket_start = tracker.bucket_start_ms;
  push(-60,100); assert(tracker.bucket_start_ms == bucket_start && tracker.count == 4);
  read_at(100); assert(reading.age_ms == 0 && reading.raw_rssi == -60);
  clear();
  for(unsigned i=0;i<=64000;++i) push(-60, i/10);
  assert(tracker.count == WIFI_SIGNAL_TRACKER_CAPACITY);
  uint16_t oldest = tracker.head, latest = (tracker.head + WIFI_SIGNAL_TRACKER_CAPACITY - 1) % WIFI_SIGNAL_TRACKER_CAPACITY;
  assert(tracker.samples[latest].ms - tracker.samples[oldest].ms >= 4000);
  read_at(6400); assert(reading.stable && reading.rssi == -60 && reading.sample_count >= 15);
  for(unsigned i=0;i<16;++i) assert(reading.history_valid[i] && reading.history[i] == -60);
  wifi_signal_tracker_reset(&tracker); read_at(6400); assert(!reading.valid); check_empty_history();
  // Backend may clear only head/count when reusing a PSRAM allocation.
  tracker.bucket_start_ms = UINT32_MAX; tracker.count = tracker.head = 0;
  push(-42,7); read_at(7); assert(reading.valid && reading.rssi == -42 && tracker.bucket_start_ms == 7);

  clear(); push(-60,UINT32_MAX-250u); push(-65,UINT32_MAX-150u);
  push(-55,UINT32_MAX-50u); push(-62,49); read_at(249);
  assert(reading.age_ms == 200 && reading.valid && reading.stable && reading.rssi == -61);
  read_at(3049); assert(!reading.valid && reading.age_ms == 3000);
  clear(); push(-70,UINT32_MAX-3u); push(-4,0); push(-65,3);
  assert(tracker.count == 1); read_at(3); assert(reading.raw_rssi == -65 && reading.history[15] == -4);
  push(-60,28); assert(tracker.count == 2);

  // Fuzz a linear ledger oracle against the production circular tracker, across wrap.
  clear(); ledger_count=0; uint32_t state=0x173A964Bu, now=UINT32_MAX-4000u;
  for(unsigned i=0;i<20000;++i) {
    state=state*1664525u+1013904223u; now += state%21u;
    int8_t rssi=(int8_t)(-110+(state>>8)%121u); push(rssi,now); oracle_push(rssi,now);
    if(i%37==0) { oracle_check(now); oracle_check(now+(state%4000u)); }
  }

  int16_t held=0; bool held_valid=false;
  reading=(wifi_signal_reading_t){.valid=true,.rssi=-60};
  assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==500 && held==-60);
  reading.rssi=-57; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==500 && held==-60);
  reading.rssi=-56; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==625 && held==-57);
  reading.rssi=-60; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==625);
  reading.rssi=-61; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==500 && held==-60);
  held_valid=false; reading.rssi=-72; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==0);
  held_valid=false; reading.rssi=-48; assert(wifi_signal_cue_level(&reading,true,-60,&held,&held_valid)==1000);
  held_valid=false; reading.rssi=-17; unsigned strong=wifi_signal_cue_level(&reading,false,0,&held,&held_valid);
  held_valid=false; reading.rssi=-4; assert(wifi_signal_cue_level(&reading,false,0,&held,&held_valid)>strong);
  unsigned previous=0;
  for(int value=INT8_MIN;value<=INT8_MAX;++value) {
    held_valid=false; reading.rssi=value;
    unsigned level=wifi_signal_cue_level(&reading,false,0,&held,&held_valid);
    assert(level>=previous && level<=WIFI_SIGNAL_CUE_LEVEL_MAX); previous=level;
  }
  reading.valid=false; assert(wifi_signal_cue_level(&reading,false,0,&held,&held_valid)==0 && !held_valid);
  assert(wifi_signal_cue_level(NULL,false,0,&held,&held_valid)==0);
  reading.valid=true; assert(wifi_signal_cue_level(&reading,false,0,NULL,&held_valid)==0);
  assert(wifi_signal_cue_level(&reading,false,0,&held,NULL)==0);
  puts("PASS: production RSSI median/hold, 32ms burst decimation, true sample age, 4s retention, peak/gap history, wrap, reference and cue hysteresis; 20k oracle frames");
}
'''


def main():
    notice = (SERVICE / "wifi_signal_tracker.c").read_text().split("#include", 1)[0]
    with tempfile.TemporaryDirectory(prefix="highboy-signal-tracker-") as temporary:
        directory = Path(temporary)
        fixture = directory / "test.c"
        fixture.write_text(notice + TEST)
        binary = directory / "test"
        sanitizer = os.environ.get("HIGHBOY_SANITIZERS", "address,undefined")
        subprocess.run([
            *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
            f"-fsanitize={sanitizer}", "-fno-sanitize-recover=all", "-I", str(SERVICE / "include"),
            str(fixture), str(SERVICE / "wifi_signal_tracker.c"), "-o", str(binary)
        ], check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=30)


if __name__ == "__main__":
    main()
