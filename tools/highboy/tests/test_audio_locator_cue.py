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

"""Exercise the production locator FX request/worker path with scheduler and audio fakes."""
from pathlib import Path
import os
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "firmware_p4/components/Drivers/audio_i2s/audio_i2s.c"


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


FIXTURE = r'''
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
/* CONSTANTS */
/* TYPES */
static bool s_ready, locked, fail_lock, fail_send, claim_stream_on_lock;
static atomic_bool s_streaming, s_locator_pending;
static atomic_uint_least32_t s_locator_generation;
static _Atomic(float) s_play_vol = 1.0f;
static void *s_fx_q;
static int16_t storage[CHUNK_SAMPLES];
static int16_t *s_chunk_buf = storage;
static fx_t queue[QUEUE_DEPTH];
static unsigned queued, sends, locks, begins, ends, silences, writes, peak;
static uint32_t samples;
static int64_t now_us;
static unsigned begin_action, silence_action;
static bool cancel_during_note, requested_during_note;
static struct { bool ui_sound_fx; } g_config_system;
void audio_i2s_locator_cancel(void);
bool audio_i2s_locator_cue(uint16_t, uint16_t, uint32_t);
static int64_t esp_timer_get_time(void) { return now_us; }
static int xQueueSend(void *q, const fx_t *fx, unsigned wait) {
  assert(q == s_fx_q && wait == 0); sends++;
  if (fail_send || queued == QUEUE_DEPTH) return 0;
  queue[queued++] = *fx; return pdTRUE;
}
static bool tx_lock(unsigned wait) {
  assert(wait == 0); locks++;
  if (fail_lock || locked) return false;
  locked = true;
  if (claim_stream_on_lock) atomic_store(&s_streaming, true);
  return true;
}
static void tx_unlock(void) { assert(locked); locked = false; }
static void inject(unsigned action) {
  if (action == 1) audio_i2s_locator_cancel();
  if (action == 2) now_us += 1000000;
  if (action == 3) atomic_store(&s_play_vol, 0.0f);
}
static esp_err_t tx_begin(unsigned rate) {
  assert(locked && rate == SAMPLE_RATE_HZ); begins++; inject(begin_action);
  return begin_action == 4 ? ESP_FAIL : ESP_OK;
}
static esp_err_t tx_end(void) { assert(locked); ends++; return ESP_OK; }
static void write_silence(int rate, int duration) {
  assert(locked && rate == SAMPLE_RATE_HZ && duration == ENV_RELEASE_MS);
  silences++; inject(silence_action); silence_action = 0;
}
static int write_all(const int16_t *pcm, int n) {
  assert(locked && n > 0 && n <= CHUNK_SAMPLES); writes++; samples += n;
  if (cancel_during_note) {
    cancel_during_note = false; audio_i2s_locator_cancel();
    requested_during_note = audio_i2s_locator_cue(1500, 45, 250);
  }
  for (int i = 0; i < n; ++i) {
    unsigned magnitude = (unsigned)abs(pcm[i]);
    if (magnitude > peak) peak = magnitude;
  }
  return n;
}
/* MODULE */
static void reset(void) {
  assert(!locked);
  s_ready = true; s_fx_q = (void *)1;
  fail_lock = fail_send = claim_stream_on_lock = cancel_during_note = requested_during_note = false;
  atomic_store(&s_streaming, false); atomic_store(&s_locator_pending, false);
  atomic_store(&s_locator_generation, 0); atomic_store(&s_play_vol, 1.0f);
  queued = sends = locks = begins = ends = silences = writes = peak = samples = 0;
  begin_action = silence_action = 0; now_us = 1000000;
  g_config_system.ui_sound_fx = false;
}
static void consume(void) {
  assert(queued > 0);
  fx_t fx = queue[0];
  memmove(queue, queue + 1, (--queued) * sizeof(queue[0]));
  play_effect(&fx);
}
static void silent_drop(void) {
  consume();
  assert(writes == 0 && !locked && !atomic_load(&s_locator_pending));
}
int main(void) {
  reset(); s_ready = false; assert(!audio_i2s_locator_cue(1500,45,250));
  s_ready = true; s_fx_q = NULL; assert(!audio_i2s_locator_cue(1500,45,250));
  s_fx_q = (void *)1;
  assert(!audio_i2s_locator_cue(899,45,250));
  assert(!audio_i2s_locator_cue(2401,45,250));
  assert(!audio_i2s_locator_cue(1500,34,250));
  assert(!audio_i2s_locator_cue(1500,56,250));
  assert(!audio_i2s_locator_cue(1500,45,0));
  assert(!audio_i2s_locator_cue(1500,45,1001));
  assert(!sends && !locks && !begins);
  atomic_store(&s_streaming,true); assert(!audio_i2s_locator_cue(1500,45,250));
  atomic_store(&s_streaming,false); audio_i2s_set_volume(0);
  assert(!audio_i2s_locator_cue(1500,45,250)); assert(!sends);

  reset(); fail_send = true; assert(!audio_i2s_locator_cue(1500,45,250));
  assert(!atomic_load(&s_locator_pending)); fail_send = false;
  assert(audio_i2s_locator_cue(1500,45,250));
  assert(!audio_i2s_locator_cue(1700,45,250));
  assert(queued == 1 && !locks && !begins && !writes);
  consume(); assert(writes && peak > 12000 && !g_config_system.ui_sound_fx);
  assert(!atomic_load(&s_locator_pending) && begins == 1 && ends == 1 && !locked);
  assert(samples == SAMPLE_RATE_HZ * 45 / 1000);

  reset(); audio_i2s_set_volume(50); assert(audio_i2s_locator_cue(1500,45,250));
  consume(); assert(peak > 3000 && peak < 3400);
  reset(); assert(audio_i2s_locator_cue(900,35,1)); consume(); assert(writes);
  reset(); assert(audio_i2s_locator_cue(2400,55,1000)); consume(); assert(writes);

  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  atomic_store(&s_streaming,true); silent_drop(); assert(!locks && !begins);
  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  fail_lock = true; silent_drop(); assert(locks == 1 && !begins);
  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  claim_stream_on_lock = true; silent_drop(); assert(locks == 1 && !begins);
  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  audio_i2s_set_volume(0); silent_drop(); assert(!locks);

  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  now_us += 250000; silent_drop(); assert(!locks);
  reset(); assert(audio_i2s_locator_cue(1500,45,250));
  audio_i2s_locator_cancel(); silent_drop(); assert(!locks);
  for (unsigned action = 1; action <= 4; ++action) {
    reset(); assert(audio_i2s_locator_cue(1500,45,250));
    begin_action = action; silent_drop(); assert(begins == 1);
    assert(ends == (action == 4 ? 0u : 1u));
  }
  for (unsigned action = 1; action <= 3; ++action) {
    reset(); assert(audio_i2s_locator_cue(1500,45,250));
    silence_action = action; silent_drop(); assert(begins == 1 && ends == 1);
  }
  // Canceling during an already-rendering note permits only that bounded note to finish.
  reset(); assert(audio_i2s_locator_cue(1500,55,250));
  cancel_during_note = true; consume();
  assert(!requested_during_note && samples == SAMPLE_RATE_HZ * 55 / 1000);
  assert(audio_i2s_locator_cue(1500,45,250)); consume();

  // Mute/resume cannot accumulate invalidated entries in the shared FX queue.
  reset();
  for (unsigned i = 0; i < 10000; ++i) {
    assert(audio_i2s_locator_cue(1500,45,250)); audio_i2s_locator_cancel();
    for (unsigned retry = 0; retry < 8; ++retry) {
      audio_i2s_locator_cancel(); assert(!audio_i2s_locator_cue(1500,45,250));
    }
    assert(queued == 1); consume(); assert(queued == 0 && !writes);
  }
  // Deadline arithmetic remains correct across the 32-bit millisecond wrap.
  reset(); now_us = (int64_t)(UINT32_MAX - 5u) * 1000;
  assert(audio_i2s_locator_cue(1500,45,20)); now_us += 10000; consume(); assert(writes);
  reset(); now_us = (int64_t)(UINT32_MAX - 5u) * 1000;
  assert(audio_i2s_locator_cue(1500,45,20)); now_us += 20000; silent_drop();
  reset(); atomic_store(&s_locator_generation, UINT32_MAX);
  assert(audio_i2s_locator_cue(1500,45,250)); audio_i2s_locator_cancel(); silent_drop();
  assert(audio_i2s_locator_cue(1500,45,250)); consume(); assert(writes);

  // Cancellation only invalidates locator entries, never unrelated FX or music.
  reset(); audio_play_chime(); assert(audio_i2s_locator_cue(1500,45,250)); audio_click();
  audio_i2s_locator_cancel(); consume(); assert(writes && ends == 1);
  unsigned before_writes = writes; consume(); assert(writes == before_writes);
  consume(); assert(writes > before_writes && ends == 2);
  reset(); locked = true; atomic_store(&s_streaming,true);
  audio_i2s_locator_cancel(); assert(locked && atomic_load(&s_streaming) && !ends);
  locked = false;
  // A full queue rejects the locator slot without changing other pending effects.
  reset(); for (unsigned i = 0; i < QUEUE_DEPTH; ++i) audio_click();
  assert(!audio_i2s_locator_cue(1500,45,250) && !atomic_load(&s_locator_pending));
  assert(queued == QUEUE_DEPTH); while (queued) consume();
  assert(audio_i2s_locator_cue(1500,45,250)); consume();
  puts("PASS: production locator FX request, volume, independent UI preference, zero-wait busy drop, startup expiry/cancel, no backlog, unrelated audio preservation and wraparound");
}
'''


def main():
    source = SOURCE.read_text()
    types = "\n".join(re.findall(r"typedef struct \{[^}]+\} (?:tone_t|fx_t);", source))
    assert "fx_t" in types and "is_locator" in types
    constants = "\n".join(re.findall(r"^#define [^\n]+", source, re.M))
    signatures = (
        "void audio_i2s_set_volume(", "static void render_note(",
        "static bool locator_current(", "static void play_effect(",
        "void audio_play_chime(", "void audio_click(",
        "bool audio_i2s_locator_cue(", "void audio_i2s_locator_cancel(",
    )
    module = "\n".join(function(source, signature) for signature in signatures)
    worker = function(source, "static void audio_task(")
    assert "play_effect(&fx);" in worker
    notice = source.split("#include", 1)[0]
    fixture = notice + FIXTURE.replace("/* CONSTANTS */", constants).replace("/* TYPES */", types)
    with tempfile.TemporaryDirectory(prefix="highboy-locator-audio-") as temporary:
        directory = Path(temporary)
        test = directory / "test.c"
        test.write_text(fixture.replace("/* MODULE */", module))
        binary = directory / "test"
        sanitizer = os.environ.get("HIGHBOY_SANITIZERS", "address,undefined")
        subprocess.run([
            *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
            f"-fsanitize={sanitizer}", "-fno-sanitize-recover=all", str(test), "-lm", "-o", str(binary)
        ], check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=30)


if __name__ == "__main__":
    main()
