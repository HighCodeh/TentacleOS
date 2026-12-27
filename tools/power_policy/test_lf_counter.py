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
import re
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
src = (ROOT / "firmware_p4/components/Drivers/lf_rfid/lf_rfid.c").read_text()
init = src[src.index("esp_err_t lf_rfid_init"):src.index("void lf_rfid_deinit")]
assert "pcnt_unit_enable(" not in init
# Exercise the installed GPIO callback, including interrupts delivered during shutdown.
sample_start = re.search(r"\besp_err_t\s+lf_rfid_sample_read\(", src).start()
production = src[src.index("#define LF_LEDC_MODE"):sample_start]
production += src[src.index("esp_err_t lf_rfid_self_test("):]
fixture = (ROOT / "tools/power_policy/lf_driver_test.c").read_text().replace("/* PRODUCTION */", production)
if __name__ == "__main__":
    components = ROOT / "firmware_p4/components"
    kernel = (components / "Core/kernel.c").read_text()
    startup = kernel[kernel.index("esp_err_t isr_ret = gpio_install_isr_service"):kernel.index("  spi_init();")]
    boot = components / "Service/boot_report"
    report = (boot / "boot_report.c").read_text()
    state = report[report.index("static boot_stage_t s_stages"):report.index("static crash_info_t s_crash")]
    api = report[report.index("void boot_report_reset("):report.index("const char *boot_report_reason_str(")]
    fixture = fixture.replace("/* KERNEL LF */", startup).replace("/* BOOT MAP */", state + api)
    console = (components / "Service/console/commands/cmd_rf.c").read_text()
    handler = console[console.index("#define LF_DEFAULT_MEASURE_MS"):console.index("#define LF_DEFAULT_READ_MS")]
    native = (components / "Service/console/commands/cmd_rfid_native.c").read_text()
    handler += native[native.index("bool cmd_rfid_native_report_idle_high("):native.index("bool cmd_rfid_native_interrupt(")]
    handler += console[console.index("static void print_lf_report("):console.index("static int cmd_rfid(")]
    fixture = fixture.replace("/* CONSOLE */", handler)
    with tempfile.TemporaryDirectory(prefix="lf-driver-") as directory:
        source = Path(directory) / "test.c"
        binary = Path(directory) / "test"
        source.write_text(fixture)
        notice = src.split("#include", 1)[0]
        (Path(directory) / "esp_err.h").write_text(notice + "typedef int esp_err_t;\n")
        (Path(directory) / "esp_system.h").write_text(notice + "typedef int esp_reset_reason_t;\n")
        (Path(directory) / "driver").mkdir()
        (Path(directory) / "driver/gpio.h").write_text(notice + "#pragma once\ntypedef int gpio_num_t;\n")
        includes = [Path(directory), components / "Drivers/lf_rfid", components / "Drivers/lf_rfid/include",
                    components / "Drivers/pins/include", boot / "include"]
        subprocess.run(["cc", "-std=c11", "-pthread", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        *["-I" + str(path) for path in includes], str(source), "-o", str(binary)],
                       check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=30)
    print("PASS: P4 LF boot stage, optional failures, production pin map, idle pad checks, UART status and load test, init/field stop, GPIO ISR retirement, passive and active PCNT, overflow and delayed windows, UART feedback and sweep, concurrent shutdown during manual controls, load timer and cancellation, bench shutdown and route restoration, failure injection, retained power and cleanup")
