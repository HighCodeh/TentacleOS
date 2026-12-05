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

"""Exercise production UHF current selection, NVS failures and session locking."""

from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
TESTS = Path(__file__).resolve().parent
SERVICE = ROOT / "firmware_p4/components/Service/uhf"
DRIVER = ROOT / "firmware_p4/components/Drivers/usb_uhf"
SOURCE = (SERVICE / "uhf_service.c").read_text()
CLI_SOURCE = (ROOT / "firmware_p4/components/Service/console/commands/cmd_uhf.c").read_text()


def function(name: str, source: str = SOURCE) -> str:
    matches = list(re.finditer(
        r"(?:static )?(?:esp_err_t|void|bool|int|uint32_t|uhf_guard_reason_t|const char \*)\s*"
        + name + r"\([^;{}]*\)\s*\{", source
    ))
    if len(matches) != 1:
        raise AssertionError(f"Expected one production definition of {name}")
    match = matches[0]
    end = match.end()
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


notice = SOURCE.split("#include", 1)[0]
constants = "\n".join(line for line in SOURCE.splitlines() if line.startswith("#define "))
globals_start = SOURCE.index("static const char *TAG")
globals_end = SOURCE.index("static void ensure_mutex(void);")
types_start = SOURCE.index("typedef struct {")
types_end = SOURCE.index("} uhf_acquisition_t;") + len("} uhf_acquisition_t;")
production = "\n".join([
    notice,
    constants,
    SOURCE[globals_start:globals_end],
    function("ensure_mutex"),
    function("elapsed_ms"),
    function("load_power_locked"),
    function("uhf_service_power_get"),
    function("uhf_service_power_set"),
    function("select_bench"),
    function("uhf_service_bench_arm_current"),
    function("uhf_service_bench_arm"),
    function("uhf_service_power_only_arm"),
    function("uhf_service_guard_get"),
    function("uhf_service_guard_reason_name"),
    function("record_power_guard"),
    function("check_power_guard"),
    function("uhf_service_start"),
    function("uhf_service_stop"),
    function("uhf_service_running"),
    function("show_power", CLI_SOURCE),
    function("power_command", CLI_SOURCE),
    function("bench_command", CLI_SOURCE),
    function("bench_expired"),
    function("route_host"),
    function("format_attachment_error"),
    function("worker"),
    function("cleanup_retry"),
])

with tempfile.TemporaryDirectory(prefix="uhf-power-") as temporary:
    directory = Path(temporary)
    (directory / "esp_err.h").write_text(notice + "#include \"uhf_power_host_stubs.h\"\n")
    (directory / "uhf_power_production.inc").write_text(production)
    (directory / "uhf_power_types.inc").write_text(notice + SOURCE[types_start:types_end])
    binary = directory / "test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-pthread",
        "-fsanitize=undefined", "-fno-omit-frame-pointer",
        "-I", str(directory), "-I", str(TESTS), "-I", str(SERVICE / "include"),
        "-I", str(DRIVER / "include"),
        "-I", str(ROOT / "firmware_p4/components/Drivers/husb320/include"),
        "-I", str(ROOT / "firmware_p4/components/Drivers/bq25896/include"),
        str(TESTS / "uhf_power_host.c"), "-o", str(binary),
    ], check=True)
    for scenario in [
        "missing_namespace", "missing_key", "persisted_500", "persisted_750", "persisted_1400",
        "invalid_stored", "stored_bench_rejected", "type_error", "read_error", "open_error", "values",
        "session", "task_failure", "save", "save_open_failure",
        "save_write_failure", "save_commit_failure", "mutex_failure", "cli",
        "save_before_start", "start_before_save",
        "bench_session", "bench_task_failure", "bench_cancel", "bench_cli",
        "bench_1400_session", "bench_1400_task_failure", "bench_1400_cli", "bench_values",
        "worker_no_enumeration", "worker_detach", "worker_reconnect", "worker_blocked_poll",
        "worker_boost_failure", "worker_no_attempt", "worker_cleanup_retry",
        "guard_diagnostics", "worker_guard_boost",
        "worker_1400_no_enumeration",
        "worker_cancel_source", "worker_cancel_boost", "worker_cancel_settle",
        "worker_cancel_route", "worker_cancel_host", "worker_detach_settle", "worker_fault_settle",
        "worker_deadline_route", "worker_deadline_host", "worker_route_retry",
        "worker_route_failure", "worker_usb_failure",
        "worker_fault_route", "worker_fault_host", "worker_detach_route", "worker_detach_host",
        "worker_physical_reconnect", "worker_1400_physical_reconnect",
        "normal_1400_cli", "normal_1400_worker", "normal_1400_guard",
        "save_1400", "save_1400_open_failure", "save_1400_write_failure", "save_1400_commit_failure",
        "worker_cancel_cc", "worker_deadline_boost", "worker_deadline_settle",
        "worker_old_cached_fault", "worker_fault_delayed_route", "worker_fault_delayed_host",
        "poweronly_session", "poweronly_task_failure", "poweronly_cancel", "poweronly_cli",
        "poweronly_worker_no_enumeration", "poweronly_worker_no_attempt",
        "poweronly_worker_cancel_settle", "poweronly_worker_detach", "poweronly_worker_guard_boost",
        "poweronly_worker_boost_failure", "poweronly_worker_cleanup_retry", "poweronly_worker_deadline_boost",
    ]:
        subprocess.run([str(binary), scenario], check=True, timeout=10)

print("PASS: UHF 82 scenarios: normal 1400 untimed/reconnect/guard, explicit bench flag, power-only zero USB/mux calls, immutable mode/10s cleanup, power/NVS/CLI, 1200/1400 bench, USB order, original 1s guard, cancellation/reconnect and 128 guard combinations; UBSan")
