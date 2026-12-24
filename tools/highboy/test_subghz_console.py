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

"""Exercise the production finite RX command against asynchronous receiver fakes."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    source = (ROOT / "firmware_p4/components/Service/console/commands/cmd_subghz.c").read_text()
    production = source[source.index("#define SUBGHZ_RX_DEFAULT_S"):
                        source.index("static int subghz_spectrum")]
    harness = source.split("#include", 1)[0] + r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <limits.h>

typedef int esp_err_t;
typedef unsigned TickType_t;
typedef int subghz_mode_t;
typedef int cc1101_preset_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define SUBGHZ_MODE_SCAN 0
#define SUBGHZ_MODE_RAW 1
#define SUBGHZ_MODE_READ 2
#define CC1101_PRESET_OOK_650KHZ 2
typedef struct {
  uint32_t seq;
  bool decoded;
  struct {
    const char *protocol_name;
    bool is_format_only;
    uint32_t serial, raw_value;
    unsigned btn, bit_count;
  } data;
} subghz_rx_result_t;

enum scenario { FINISH_RESULT, LAST_POLL_RESULT, LATE_DMA, NO_DMA, WORKER_ERROR,
                CLEANUP_ERROR, STOP_STUCK, UNKNOWN_RESULT, START_BUSY, FINISH_STUCK };
static enum scenario s_case;
static int64_t s_now, s_finish_at, s_stop_at;
static unsigned s_tick_ms, s_finish_calls, s_stop_calls, s_discard_calls;
static unsigned s_error_leds, s_warning_leds, s_start_calls;
static subghz_mode_t s_expected_mode;
static int s_expected_preset;
static bool s_running, s_reported, s_stopped;
static esp_err_t s_error;
static subghz_rx_result_t s_result;
static char s_output[8192];
static size_t s_output_size;
static const char *TAG = "SUBGHZ_CONSOLE";

static int record_output(const char *format, ...) {
  va_list args;
  va_start(args, format);
  int count = vsnprintf(s_output + s_output_size, sizeof(s_output) - s_output_size, format, args);
  va_end(args);
  assert(count >= 0 && (size_t)count < sizeof(s_output) - s_output_size);
  s_output_size += (size_t)count;
  if (strstr(format, "serial=")) s_reported = true;
  return count;
}
#define printf record_output
#define ESP_LOGI(tag, ...) ((void)(tag), record_output(__VA_ARGS__))
#define ESP_LOGW(tag, ...) ((void)(tag), record_output(__VA_ARGS__))
#define ESP_LOGE(tag, ...) ((void)(tag), record_output(__VA_ARGS__))
#define pdMS_TO_TICKS(ms) ((ms) / s_tick_ms)
static int64_t esp_timer_get_time(void) { return s_now; }
static const char *esp_err_to_name(esp_err_t error) { assert(error == ESP_FAIL); return "ESP_FAIL"; }
static void led_signal_error(void) { ++s_error_leds; }
static void led_signal_warning(void) { ++s_warning_leds; }
static bool subghz_receiver_is_running(void) { return s_running; }
static esp_err_t subghz_receiver_get_error(void) { return s_error; }
static bool subghz_receiver_get_result(subghz_rx_result_t *result) {
  *result = s_result;
  return result->seq != 0;
}
static esp_err_t subghz_receiver_start(subghz_mode_t mode, int preset, uint32_t frequency) {
  assert(mode == s_expected_mode);
  assert(preset == s_expected_preset && frequency == 433920000);
  ++s_start_calls;
  if (s_case == START_BUSY) return ESP_FAIL;
  s_running = true;
  return ESP_OK;
}
static void subghz_receiver_finish(void) {
  ++s_finish_calls;
  if (s_case == NO_DMA || s_case == FINISH_STUCK || s_case == STOP_STUCK ||
      (s_case == LATE_DMA && s_now < 1100000)) return;
  if (!s_finish_at) s_finish_at = s_now + 100000;
}
static void subghz_receiver_stop(void) {
  ++s_stop_calls;
  s_stop_at = s_now + 100000;
  s_stopped = true;
}
static void subghz_receiver_discard(void) {
  assert(!s_running);
  if (s_result.seq && s_result.decoded) assert(s_reported);
  ++s_discard_calls;
  s_result.seq = 0;
}
static void publish(bool decoded) {
  s_result = (subghz_rx_result_t){.seq=7, .decoded=decoded,
      .data={.protocol_name="Princeton", .serial=0xA1B2C3, .raw_value=0xA1B2C3, .bit_count=24}};
}
static void vTaskDelay(TickType_t ticks) {
  assert(ticks > 0);
  s_now += (int64_t)ticks * s_tick_ms * 1000;
  assert(s_now <= 3200000);
  if (s_case == LAST_POLL_RESULT && s_now >= 1000000 && !s_stopped) {
    publish(true);
    s_running = false;
  }
  if (s_case == WORKER_ERROR && s_now >= 500000) s_error = ESP_FAIL;
  if (s_finish_at && s_now >= s_finish_at && s_running && !s_stopped) {
    publish(s_case != UNKNOWN_RESULT);
    s_running = false;
    if (s_case == CLEANUP_ERROR) s_error = ESP_FAIL;
  }
  if (s_stopped && s_now >= s_stop_at && s_case != STOP_STUCK) s_running = false;
}
""" + production + r"""
static unsigned occurrences(const char *needle) {
  unsigned count = 0;
  const char *at = s_output;
  while ((at = strstr(at, needle))) { ++count; at += strlen(needle); }
  return count;
}
static void reset(enum scenario scenario, unsigned tick_ms) {
  s_case=scenario; s_tick_ms=tick_ms;
  s_now=s_finish_at=s_stop_at=0;
  s_finish_calls=s_stop_calls=s_discard_calls=s_error_leds=s_warning_leds=s_start_calls=0;
  s_running=s_reported=s_stopped=false;
  s_error=ESP_OK;
  s_expected_mode=SUBGHZ_MODE_SCAN; s_expected_preset=CC1101_PRESET_OOK_650KHZ;
  memset(&s_result, 0, sizeof(s_result));
  memset(s_output, 0, sizeof(s_output)); s_output_size=0;
}
int main(void) {
  char *args[]={"rx", "433920000", "1", "unused"};
  char *argv[]={"subghz", args[0], args[1], args[2], "raw", "3", "extra"};
  for (unsigned tick=1; tick<=100; tick*=10) {
    for (enum scenario scenario=FINISH_RESULT; scenario<=FINISH_STUCK; ++scenario) {
      reset(scenario, tick);
      int rc=subghz_rx(4, argv);
      if (scenario == START_BUSY) {
        assert(rc == 1 && !s_finish_calls && !s_stop_calls && !s_discard_calls);
      } else if (scenario == STOP_STUCK) {
        assert(rc == 1 && s_running && s_stop_calls == 1 && !s_discard_calls);
        assert(s_error_leds == 1 && strstr(s_output, "still owns the radio"));
        assert(!strstr(s_output, "subghz: stopped"));
      } else {
        assert(!s_running && s_stop_calls == 1 && s_discard_calls == 1);
        assert(occurrences("subghz: stopped") == 1);
        if (scenario == WORKER_ERROR || scenario == CLEANUP_ERROR) {
          assert(rc == 1 && s_error_leds == 1 && strstr(s_output, "ESP_FAIL"));
        } else if (scenario == NO_DMA || scenario == FINISH_STUCK) {
          assert(rc == 1 && !s_reported && s_warning_leds == 1);
          assert(strstr(s_output, "pending capture cancelled"));
          assert(s_now >= 2100000 && s_now <= 2200000);
        } else {
          assert(rc == 0 && !s_error_leds && !s_warning_leds);
          assert(s_now >= 1000000 && s_now <= 1300000);
          assert(occurrences(scenario == UNKNOWN_RESULT ? "RAW captured" : "serial=0xA1B2C3") == 1);
        }
        if (scenario == LATE_DMA) assert(s_finish_calls >= 2 && s_now >= 1200000);
        if (scenario == LAST_POLL_RESULT) assert(!s_finish_calls && s_reported);
      }
    }
  }
  reset(FINISH_RESULT, 10);
  uint32_t last = 0;
  publish(true);
  s_result.data.is_format_only = true;
  s_result.data.protocol_name = "FramingOnly";
  s_result.data.bit_count = 56;
  report_rx_result(&last);
  report_rx_result(&last);
  assert(occurrences("FramingOnly bits=56 (format only, RX)") == 1 && !occurrences("serial="));
  reset(UNKNOWN_RESULT, 10);
  s_expected_mode=SUBGHZ_MODE_RAW;
  assert(subghz_rx(5, argv) == 0 && occurrences("RAW captured") == 1);
  reset(FINISH_RESULT, 10);
  argv[3]="0";
  assert(subghz_rx(4, argv) == 1 && !s_start_calls);
  argv[3]="1"; argv[4]="read";
  char *presets[]={"1", "2", "3", "4"};
  for (int i=0; i<4; ++i) {
    reset(FINISH_RESULT, 10); s_expected_mode=SUBGHZ_MODE_READ; s_expected_preset=i+1;
    argv[5]=presets[i];
    assert(subghz_rx(6, argv) == 0 && s_start_calls == 1 && strstr(s_output,"mode=read"));
  }
  char *bad[]={"0", "5", "-1", "3oops", "4294967296", ""};
  for (unsigned i=0; i<sizeof(bad)/sizeof(bad[0]); ++i) {
    reset(FINISH_RESULT, 10); argv[5]=bad[i];
    assert(subghz_rx(6, argv) == 1 && !s_start_calls);
  }
  reset(FINISH_RESULT, 10); argv[5]="3"; argv[4]="typo";
  assert(subghz_rx(6, argv) == 1 && !s_start_calls);
  argv[4]="read";
  assert(subghz_rx(7, argv) == 1 && !s_start_calls);
  return 0;
}
"""
    with tempfile.TemporaryDirectory(prefix="subghz-console-") as temporary:
        work = Path(temporary)
        (work / "test.c").write_text(harness)
        command = [os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                   "-fno-sanitize-recover=all", "-g"]
        sanitizer = os.environ.get("HIGHBOY_SANITIZERS", "address,undefined")
        if sanitizer:
            command.append(f"-fsanitize={sanitizer}")
        subprocess.run(command + [str(work / "test.c"), "-o", str(work / "test")], check=True)
        subprocess.run([str(work / "test")], check=True, timeout=30)
    print("PASS: production RX command drains final/late results, bounds finish/stop, reports errors, "
          "retains stuck ownership and never discards before IDLE; legacy scan/raw and explicit read presets1..4; 1/10/100 ms ticks")


if __name__ == "__main__":
    main()
