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
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
NOTICE = Path(__file__).read_text().split('"""', 1)[0].split("\n", 1)[1]
with tempfile.TemporaryDirectory(prefix="highboy-build-gate-") as directory:
    work = Path(directory)
    scripts = work / "tools/highboy"
    scripts.mkdir(parents=True)
    shutil.copy2(ROOT / "tools/highboy/build.command", scripts / "build.command")
    (scripts / "test_all.command").write_text('#!/bin/bash\n' + NOTICE + 'printf "tests\\n" >> "$GATE_LOG"\nexit "$GATE_FAILURE"\n')
    (work / ".highboy-build.env").write_text(NOTICE)
    binary = work / "bin"
    binary.mkdir()
    shim = binary / "bash"
    shim.write_text('#!/bin/bash\n' + NOTICE + '''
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
    shutil.copy2(ROOT / "tools/highboy/test_colors.sh", script.parent / "test_colors.sh")
    shutil.copy2(ROOT / "tools/highboy/test_environment.sh", script.parent / "test_environment.sh")
    for name in ("test_workspace.py", "test_workspace.sh"):
        shutil.copy2(ROOT / "tools/highboy" / name, script.parent / name)
    binary = work / "bin"
    binary.mkdir()
    for name in ("bash", "python3", "node"):
        shim = binary / name
        shim.write_text('#!/bin/bash\n' + NOTICE + '''
if [ "$1" = "-u" ]; then shift; fi
case "$1" in
  */test_workspace.py) exec "$GATE_PYTHON" "$@" ;;
  */test_all.command) exec /bin/bash "$@" ;;
  */test_output.py) cat; exit "${TEST_DISPLAY_FAILURE:-0}" ;;
  */test_dependencies.py) suite=Dependencies ;;
  */test.command) suite=Host ;;
  */test_ui.command) suite=UI ;;
  */test_sdmmc.py) suite=SDMMC ;;
  --test) suite=WebUI ;;
  *) exit 99 ;;
esac
printf '%s\\n' "$suite" >> "$GATE_LOG"
printf '%s\\n' "$TMPDIR" >> "$GATE_WORKSPACES"
test "$TMPDIR" = "$TMP" && test "$TMPDIR" = "$TEMP" || exit 98
if [ "$suite" = "$FAILED_SUITE" ]; then exit 9; fi
''')
        shim.chmod(0o755)
    tee = binary / "tee"
    tee.write_text('#!/bin/bash\n' + NOTICE + '/usr/bin/tee "$@"\nexit "${TEST_TEE_FAILURE:-0}"\n')
    tee.chmod(0o755)
    def run_gate(environment):
        workspace_log = work / "workspace-paths"
        workspace_log.unlink(missing_ok=True)
        environment.update({"GATE_PYTHON": sys.executable,
                            "GATE_WORKSPACES": str(workspace_log),
                            "TMPDIR": str(work / "foreign temp"),
                            "TMP": str(work / "foreign temp"),
                            "TEMP": str(work / "foreign temp")})
        result = subprocess.run(["/bin/bash", str(script)], env=environment,
                                capture_output=True, text=True, timeout=30)
        paths = set(workspace_log.read_text().splitlines())
        assert len(paths) == 1, paths
        workspace = Path(paths.pop())
        assert workspace.parent.resolve() == Path('/tmp').resolve(), workspace
        assert not workspace.exists(), workspace
        for line in result.stdout.splitlines():
            if line.startswith("Test logs: "):
                logs = Path(line.removeprefix("Test logs: "))
                assert logs.parent.resolve() == Path('/tmp').resolve(), logs
                assert logs.name.startswith('highboy-test-logs.')
                assert logs.is_dir(), 'Diagnostic logs must survive workspace cleanup'
                shutil.rmtree(logs)
        return result

    for failure in ("", "Dependencies", "Host", "UI", "WebUI", "SDMMC"):
        log = work / (failure or "success")
        env = {**os.environ, "PATH": str(binary)+os.pathsep+os.environ["PATH"],
               "HIGHBOY_P4_IDF_PATH": "/fake/sdk", "GATE_LOG": str(log),
               "FAILED_SUITE": failure}
        result = run_gate(env)
        assert result.returncode == (9 if failure == "Dependencies" else 1 if failure else 0), result.stderr
        expected = ["Dependencies"] if failure == "Dependencies" else ["Dependencies", "Host", "UI", "WebUI", "SDMMC"]
        assert log.read_text().splitlines() == expected
        assert ("All registered offline test suites passed." in result.stdout) == (not failure)
        if failure and failure != "Dependencies":
            summary = result.stdout.split("Offline test summary:", 1)[1]
            assert f"FAIL: {failure}" in summary
            assert "Full logs:" in summary
        elif not failure:
            assert "FAIL:" not in result.stdout
    env.update({"FAILED_SUITE": "", "TEST_TEE_FAILURE": "7", "GATE_LOG": str(work / "logging-failure")})
    result = run_gate(env)
    assert result.returncode == 1
    assert "4 test suite(s) failed" in result.stderr
    assert "test exit=0, log exit=7" in result.stdout
    assert "All registered offline test suites passed." not in result.stdout
    env.update({"TEST_TEE_FAILURE": "0", "TEST_DISPLAY_FAILURE": "8", "GATE_LOG": str(work / "display-failure")})
    result = run_gate(env)
    assert result.returncode == 1
    assert "4 test suite(s) failed" in result.stderr
    assert "test exit=0, log exit=0, display exit=8" in result.stdout
    assert "All registered offline test suites passed." not in result.stdout
print("PASS: suite and log-write failures block the build and remain visible in the final summary")
