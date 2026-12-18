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

"""Verify the real build entry point blocks both chips after failed tests."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="highboy-build-gate-") as directory:
    work = Path(directory)
    scripts = work / "tools/highboy"
    scripts.mkdir(parents=True)
    shutil.copy2(ROOT / "tools/highboy/build.command", scripts / "build.command")
    (scripts / "test_all.command").write_text('#!/bin/bash\nprintf "tests\\n" >> "$GATE_LOG"\nexit "$GATE_FAILURE"\n')
    (work / ".highboy-build.env").write_text("")
    binary = work / "bin"
    binary.mkdir()
    shim = binary / "bash"
    shim.write_text('''#!/bin/bash
case "$2" in
  p4|c5) printf '%s\\n' "$2" >> "$GATE_LOG"; exit 0 ;;
esac
exec /bin/bash "$@"
''')
    shim.chmod(0o755)
    for failure in (0, 7):
        log = work / f"result-{failure}"
        env = {**os.environ, "PATH": str(binary)+os.pathsep+os.environ["PATH"],
               "HIGHBOY_BUILD_ENV": str(work/".highboy-build.env"),
               "GATE_LOG": str(log), "GATE_FAILURE": str(failure)}
        result = subprocess.run(["/bin/bash", str(scripts/"build.command"), "--test"],
                                env=env, capture_output=True, text=True, timeout=30)
        assert result.returncode == (1 if failure else 0), result.stderr
        assert log.read_text().splitlines() == (["tests"] if failure else ["tests", "c5", "p4"])
        if failure:
            assert "Firmware compilation was not started" in result.stderr
    result = subprocess.run(["/bin/bash", str(scripts/"build.command"), "--invalid"],
                            env=env, capture_output=True, text=True, timeout=30)
    assert result.returncode == 2
print("PASS: test gate runs once before both targets and blocks compilation on failure")

with tempfile.TemporaryDirectory(prefix="highboy-suite-gate-") as directory:
    work = Path(directory)
    script = work / "tools/highboy/test_all.command"
    script.parent.mkdir(parents=True)
    shutil.copy2(ROOT / "tools/highboy/test_all.command", script)
    binary = work / "bin"
    binary.mkdir()
    for name in ("bash", "python3", "node"):
        shim = binary / name
        shim.write_text('''#!/bin/bash
case "$1" in
  */test.command) suite=Host ;;
  */test_ui.command) suite=UI ;;
  */test_sdmmc.py) suite=SDMMC ;;
  --test) suite=WebUI ;;
  *) exit 99 ;;
esac
printf '%s\\n' "$suite" >> "$GATE_LOG"
if [ "$suite" = "$FAILED_SUITE" ]; then exit 9; fi
''')
        shim.chmod(0o755)
    for failure in ("", "Host", "UI", "WebUI", "SDMMC"):
        log = work / (failure or "success")
        env = {**os.environ, "PATH": str(binary)+os.pathsep+os.environ["PATH"],
               "HIGHBOY_P4_IDF_PATH": "/fake/sdk", "GATE_LOG": str(log),
               "FAILED_SUITE": failure}
        result = subprocess.run(["/bin/bash", str(script)], env=env,
                                capture_output=True, text=True, timeout=30)
        assert result.returncode == (1 if failure else 0), result.stderr
        assert log.read_text().splitlines() == ["Host", "UI", "WebUI", "SDMMC"]
print("PASS: each offline suite failure blocks the build after collecting all suite results")
