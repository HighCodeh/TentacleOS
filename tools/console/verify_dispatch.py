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

"""Verify P4 UART and Host Link calls reach the execution guard in the linked ELF."""
import argparse
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("elf")
parser.add_argument("--objdump", default="riscv32-esp-elf-objdump")
args = parser.parse_args()
assembly = subprocess.check_output([args.objdump, "-d", args.elf], text=True)
caller = None
wrapped = set()
unwrapped = set()
internal_guard = False
for line in assembly.splitlines():
    symbol = re.match(r"^[0-9a-f]+ <([^>]+)>:$", line)
    if symbol:
        caller = symbol.group(1)
        continue
    if caller is None:
        continue
    if re.search(r"\b(?:jal|jalr|j)\b.*<__wrap_esp_console_run>", line):
        wrapped.add(caller)
    if re.search(r"\b(?:jal|jalr|j)\b.*<esp_console_run>", line):
        unwrapped.add(caller)
    if caller == "__wrap_esp_console_run":
        address = re.search(r"# ([0-9a-f]+) <s_is_running", line)
        if address and 0x4FF00000 <= int(address.group(1), 16) < 0x50000000:
            internal_guard = True
for required in ("do_console_exec", "esp_console_repl_task"):
    if not any(name == required or name.startswith(required + ".") for name in wrapped):
        raise SystemExit("Missing guarded caller: " + required)
if unwrapped != {"__wrap_esp_console_run"}:
    raise SystemExit("Unexpected direct SDK parser callers: " + repr(sorted(unwrapped)))
if not internal_guard:
    raise SystemExit("Execution guard was not verified in P4 internal RAM")
print("P4 ELF: UART and Host Link guarded; SDK parser reachable only through guard; guard in internal RAM")
