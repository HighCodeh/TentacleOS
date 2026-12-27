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

"""Check common test temporary paths and cleanup with explicit local fixtures."""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import Mock, call, patch

ROOT = Path(__file__).resolve().parents[2]
MANAGER = ROOT / "tools/highboy/test_workspace.py"
BOOTSTRAP = ROOT / "tools/highboy/test_workspace.sh"
spec = importlib.util.spec_from_file_location("workspace_manager", MANAGER)
manager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manager)


class TestWorkspaces(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="test-workspace-check-", dir="/tmp")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.foreign = self.root / "caller temp with spaces"
        self.foreign.mkdir()
        self.sentinel = self.foreign / "keep"
        self.sentinel.write_text("caller-owned")
        self.report = self.root / "report.json"
        self.environment = {**os.environ, "TMPDIR": str(self.foreign),
                            "TMP": str(self.foreign), "TEMP": str(self.foreign),
                            "WORKSPACE_REPORT": str(self.report)}
        self.environment.pop("HIGHBOY_TEST_WORKSPACE", None)
        self.environment.pop("HIGHBOY_TEST_STOP_GRACE", None)

    def execute(self, command, expected=0):
        result = subprocess.run([sys.executable, str(MANAGER), "--", *command],
                                env=self.environment, capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        for line in result.stdout.splitlines():
            if line.startswith("Temporary test workspace: "):
                path = Path(line.split(": ", 1)[1].split(" (removed", 1)[0])
                self.assertEqual(path.parent.resolve(), Path("/tmp").resolve())
                self.assertFalse(path.exists(), path)
        self.assertEqual(list(self.foreign.iterdir()), [self.sentinel])
        self.assertEqual(self.sentinel.read_text(), "caller-owned")
        return result

    def test_python_node_and_shell_share_owned_tmp(self):
        node = shutil.which("node")
        self.assertIsNotNone(node, "Node is a required offline-test dependency")
        code = """
import json, os, stat, subprocess, sys, tempfile
from pathlib import Path
work=Path(os.environ['HIGHBOY_TEST_WORKSPACE'])
python_path=Path(tempfile.mkdtemp(prefix='python-'))
shell_path=Path(subprocess.check_output(['bash','-c','mktemp -d "$TMPDIR/shell.XXXXXX"'],text=True).strip())
node_path=Path(subprocess.check_output([sys.argv[1],'-e',
 'const fs=require("node:fs"),os=require("node:os"),path=require("node:path"); console.log(fs.mkdtempSync(path.join(os.tmpdir(),"node-")))'],text=True).strip())
report={'work':str(work),'paths':[str(p) for p in (python_path,shell_path,node_path)],
        'variables':[os.environ[key] for key in ('TMPDIR','TMP','TEMP')],
        'mode':stat.S_IMODE(work.stat().st_mode),'arguments':sys.argv[2:]}
Path(os.environ['WORKSPACE_REPORT']).write_text(json.dumps(report))
"""
        before = {key: os.environ.get(key) for key in ("TMPDIR", "TMP", "TEMP")}
        self.execute([sys.executable, "-c", code, node, "spaces and ç", "{workspace}/argument path"])
        report = json.loads(self.report.read_text())
        work = Path(report["work"])
        self.assertEqual(report["variables"], [str(work)] * 3)
        self.assertEqual(report["mode"], stat.S_IRWXU)
        self.assertEqual(report["arguments"], ["spaces and ç", str(work / "argument path")])
        for name in report["paths"]:
            self.assertEqual(Path(name).parent.resolve(), work.resolve())
            self.assertFalse(Path(name).exists())
        self.assertEqual(before, {key: os.environ.get(key) for key in before})

    def test_abrupt_child_failure_cleans_unmanaged_files(self):
        code = """
import os,tempfile
from pathlib import Path
work=Path(os.environ['HIGHBOY_TEST_WORKSPACE'])
(work/'compiler-object').write_bytes(b'object')
Path(tempfile.mkdtemp()).joinpath('unfinished').write_bytes(b'partial')
os._exit(23)
"""
        self.execute([sys.executable, "-c", code], expected=23)

    def test_missing_executable_cleans(self):
        result = self.execute([str(self.root / "absent command")], expected=1)
        self.assertIn("Test workspace failed:", result.stderr)

    def test_missing_command_does_not_allocate(self):
        result = self.execute([], expected=1)
        self.assertNotIn("Temporary test workspace:", result.stdout)

    def test_caller_output_and_symlink_target_survive(self):
        code = """
import os
from pathlib import Path
work=Path(os.environ['HIGHBOY_TEST_WORKSPACE'])
outside=Path(os.environ['WORKSPACE_REPORT']).parent/'caller temp with spaces'
(work/'outside').symlink_to(outside,target_is_directory=True)
Path(os.environ['WORKSPACE_REPORT']).write_text('saved result')
"""
        self.execute([sys.executable, "-c", code])
        self.assertEqual(self.report.read_text(), "saved result")

    def make_runner(self):
        runner = self.root / "runner with spaces.sh"
        notice = MANAGER.read_text().split('"""', 1)[0].split("\n", 1)[1]
        runner.write_text("#!/bin/bash\n" + notice + """
set -euo pipefail
source "$WORKSPACE_BOOTSTRAP"
test_workspace_enter "$0" "$@"
if [ "${1:-}" != child ]; then
  printf '%s\n' "$HIGHBOY_TEST_WORKSPACE" > "$WORKSPACE_REPORT"
  bash "$0" child
else
  printf '%s\n' "$HIGHBOY_TEST_WORKSPACE" >> "$WORKSPACE_REPORT"
fi
""")
        self.environment["WORKSPACE_BOOTSTRAP"] = str(BOOTSTRAP)
        return runner

    def test_direct_and_nested_shell_runner_use_one_workspace(self):
        runner = self.make_runner()
        result = subprocess.run(["bash", str(runner)], env=self.environment,
                                capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        paths = self.report.read_text().splitlines()
        self.assertEqual(len(paths), 2)
        self.assertEqual(paths[0], paths[1])
        self.assertFalse(Path(paths[0]).exists())
        self.assertEqual(Path(paths[0]).parent.resolve(), Path("/tmp").resolve())
        self.assertEqual(result.stdout.count("Temporary test workspace: "), 1)

    def test_unrelated_or_stale_workspace_environment_is_not_adopted(self):
        runner = self.make_runner()
        for value in (str(self.foreign), "/tmp/highboy-tests.does-not-exist"):
            with self.subTest(workspace=value):
                self.environment.update({"HIGHBOY_TEST_WORKSPACE": value,
                                         "TMPDIR": value, "TMP": value, "TEMP": value})
                result = subprocess.run(["bash", str(runner)], env=self.environment,
                                        capture_output=True, text=True, timeout=20)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                workspace = self.report.read_text().splitlines()[0]
                self.assertNotEqual(workspace, value)
                self.assertFalse(Path(workspace).exists())
                self.assertEqual(self.sentinel.read_text(), "caller-owned")

    def test_darwin_rechecks_disappearing_group_after_reaping_leader(self):
        process = Mock(pid=4242, returncode=-signal.SIGTERM)
        for signum in (0, signal.SIGTERM, signal.SIGKILL):
            with self.subTest(signum=signum), patch.object(manager.sys, "platform", "darwin"), \
                 patch.object(manager.time, "sleep") as sleep, \
                 patch.object(manager.os, "killpg", side_effect=[PermissionError(),
                                                               ProcessLookupError()]) as send:
                if signum:
                    self.assertFalse(manager.signal_group(process, signum))
                else:
                    self.assertFalse(manager.group_exists(process))
                self.assertEqual(send.call_args_list, [call(process.pid, signum), call(process.pid, 0)])
                sleep.assert_called_once_with(manager.GROUP_RECHECK_SECONDS)

    def test_group_permission_errors_still_fail_cleanup(self):
        for platform, status, probe in (("darwin", None, []), ("linux", 0, []),
                                        ("darwin", 0, [PermissionError()]), ("darwin", 0, [None])):
            process = Mock(pid=4242, returncode=status)
            with self.subTest(platform=platform, status=status, probe=probe), \
                 patch.object(manager.sys, "platform", platform), patch.object(manager.time, "sleep"), \
                 patch.object(manager.os, "killpg", side_effect=[PermissionError(), *probe]) as send:
                with self.assertRaises(PermissionError):
                    manager.signal_group(process, signal.SIGTERM)
                self.assertEqual(send.call_args_list, [call(process.pid, signal.SIGTERM)] +
                                 [call(process.pid, 0)] * len(probe))

    def test_nested_ui_interruption_cleans_both_workspaces(self):
        code = """
import signal,sys,time
from pathlib import Path
signal.signal(signal.SIGTERM,signal.SIG_IGN)
Path(sys.argv[2]).write_text(sys.argv[1])
time.sleep(30)
"""
        bridge = """
import subprocess,sys
sys.exit(subprocess.call([sys.executable,sys.argv[1],'--',sys.executable,'-c',
                         sys.argv[2],chr(123)+'workspace}',sys.argv[3]]))
"""
        ui = ROOT / "tools/highboy/ui_test_workspace.py"
        process = subprocess.Popen([sys.executable, str(MANAGER), "--", sys.executable,
                                    "-c", bridge, str(ui), code, str(self.report)],
                                   env=self.environment, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
        try:
            deadline = time.monotonic() + 10
            while not self.report.exists() and process.poll() is None and time.monotonic() < deadline:
                time.sleep(0.02)
            self.assertTrue(self.report.exists(), "Nested UI fixture did not start")
            process.terminate()
            output, errors = process.communicate(timeout=20)
            self.assertEqual(process.returncode, 128 + signal.SIGTERM, output + errors)
            self.assertIn("Temporary UI workspace removed.", output)
            self.assertIn("Temporary test workspace removed.", output)
            self.assertFalse(Path(self.report.read_text()).exists())
        finally:
            if process.poll() is None:
                process.terminate()
            process.communicate(timeout=40)

    def test_root_creation_failure_does_not_launch_a_child(self):
        with patch.object(manager.tempfile, "TemporaryDirectory", side_effect=PermissionError("denied")), \
             patch.object(manager.subprocess, "Popen") as spawn:
            with self.assertRaises(PermissionError):
                manager.run(["unused"])
            spawn.assert_not_called()

    def test_nested_owner_obeys_parent_stop_budget(self):
        code = """
import json,os,signal,sys,time
from pathlib import Path
signal.signal(signal.SIGTERM,signal.SIG_IGN)
signal.signal(signal.SIGINT,signal.SIG_IGN)
report=Path(sys.argv[2])
ready=report.with_suffix('.ready')
ready.write_text(json.dumps({'workspace':sys.argv[1],'group':os.getpgrp()}))
ready.replace(report)
time.sleep(60)
"""
        bridge = """
import runpy,sys
from pathlib import Path
sys.path.insert(0,str(Path(sys.argv[1]).parent))
import test_workspace
test_workspace.STOP_TIMEOUT *= 2
sys.argv=[sys.argv[1],'--',sys.executable,'-c',sys.argv[2],chr(123)+'workspace}',sys.argv[3]]
runpy.run_path(sys.argv[0],run_name='__main__')
"""
        for signum in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(signal=signum):
                self.report.unlink(missing_ok=True)
                process = subprocess.Popen([sys.executable, str(MANAGER), "--", sys.executable,
                    "-c", bridge, str(ROOT / "tools/highboy/ui_test_workspace.py"), code, str(self.report)],
                    env=self.environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                completed = False
                try:
                    deadline = time.monotonic() + 10
                    while not self.report.exists() and process.poll() is None and time.monotonic() < deadline:
                        time.sleep(0.02)
                    self.assertTrue(self.report.exists(), "Nested child did not start")
                    report = json.loads(self.report.read_text())
                    process.send_signal(signum)
                    output, errors = process.communicate(timeout=12)
                    completed = True
                    self.assertEqual(process.returncode, 128 + signum, output + errors)
                    self.assertIn("Temporary UI workspace removed.", output)
                    self.assertIn("Temporary test workspace removed.", output)
                    self.assertFalse(Path(report["workspace"]).exists())
                    self.assertEqual(self.sentinel.read_text(), "caller-owned")
                finally:
                    if not completed:
                        if self.report.exists():
                            report = json.loads(self.report.read_text())
                            try:
                                os.killpg(report["group"], signal.SIGKILL)
                            except ProcessLookupError:
                                pass
                            shutil.rmtree(report["workspace"], ignore_errors=True)
                        if process.poll() is None:
                            process.terminate()
                        process.communicate(timeout=15)

    def test_invalid_stop_budget_does_not_allocate_or_launch(self):
        for value in ("0", "-1", "nan", "inf", "6", "invalid"):
            with self.subTest(value=value), patch.dict(os.environ, {manager.STOP_GRACE_ENV: value}), \
                 patch.object(manager.tempfile, "TemporaryDirectory") as allocate, \
                 patch.object(manager.subprocess, "Popen") as spawn:
                with self.assertRaises(ValueError):
                    manager.run(["unused"])
                allocate.assert_not_called()
                spawn.assert_not_called()

    def test_unsupported_platform_explains_wsl_before_any_allocation(self):
        for platform in ("win32", "cygwin"):
            with self.subTest(platform=platform), patch.object(manager.sys, "platform", platform), \
                 patch.object(manager.tempfile, "TemporaryDirectory") as allocate:
                with self.assertRaisesRegex(ValueError, "Windows use WSL"):
                    manager.run(["unused"])
                allocate.assert_not_called()

    def test_supported_platforms_choose_literal_tmp(self):
        for platform in ("darwin", "linux"):
            with self.subTest(platform=platform), patch.object(manager.sys, "platform", platform), \
                 patch.object(manager.tempfile, "TemporaryDirectory", side_effect=PermissionError("probe")) as allocate:
                with self.assertRaises(PermissionError):
                    manager.run(["unused"])
                allocate.assert_called_once_with(prefix="highboy-tests.", dir="/tmp")


if __name__ == "__main__":
    unittest.main()
