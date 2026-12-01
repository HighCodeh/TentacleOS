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

"""Exercise production LF counter lifecycle with injected SDK failures."""
from pathlib import Path
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
src = (ROOT / "firmware_p4/components/Drivers/lf_rfid/lf_rfid.c").read_text()
init = src[src.index("esp_err_t lf_rfid_init"):src.index("void lf_rfid_deinit")]
assert "pcnt_unit_enable(" not in init
# Compile the measurement lifecycle verbatim; report arithmetic is outside this test.
body = src[src.index("static esp_err_t measure_feedback("):src.index("  out->requested_hz = reference_hz;")]+"return ESP_OK;\n}\n"
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef int esp_err_t;
typedef struct { int unused; } lf_rfid_field_report_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
#define LF_MEASURE_MIN_MS 1
#define LF_MEASURE_MAX_MS 1000
#define LF_PCNT_CHUNK_MS 100
#define pdMS_TO_TICKS(x) (x)
#define ESP_LOGE(...) ((void)0)
static bool s_initialized=true, enabled, interrupts;
static int s_carrier_counter, step, fail, acquired, released;
static int op(void) { return ++step==fail ? 9 : ESP_OK; }
static void reset_measurement_state(void) {}
static int set_measurement_interrupts(bool a,bool b) { interrupts=b;return 0; }
static int pcnt_unit_enable(int u) { int r=op();if(!r){assert(!enabled);enabled=true;acquired++;}return r; }
static int pcnt_unit_disable(int u) { assert(enabled);enabled=false;released++;return 0; }
static int pcnt_unit_clear_count(int u) {assert(enabled);return op();}
static int pcnt_unit_start(int u) {assert(enabled);return op();}
static int pcnt_unit_stop(int u) {assert(enabled);return op();}
static int pcnt_unit_get_count(int u,int *n) {*n=12500;return op();}
static int64_t esp_timer_get_time(void) { static int64_t t;return t+=100000; }
static void vTaskDelay(int t) {}
"""
main = r"""
int main(void) {
 for(fail=0;fail<=9;fail++) {
  step=acquired=released=0;enabled=interrupts=false;
  lf_rfid_field_report_t report;
  int r=measure_feedback(200,125000,125000,true,&report);
  assert(r==(fail ? 9 : 0));assert(!enabled && !interrupts);
  assert(acquired==released);
 }
}
"""
with tempfile.TemporaryDirectory() as directory:
    source=Path(directory)/"test.c"
    binary=Path(directory)/"test"
    source.write_text(fixture+body+main)
    subprocess.run(["cc","-std=c11","-fsanitize=address,undefined",str(source),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
print("PASS: LF PCNT idle at boot, balanced power lock across success and SDK failures")
