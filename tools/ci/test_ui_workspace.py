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

"""Verify real UI workspace ownership with isolated fake suite commands."""
import os
from pathlib import Path
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]
MANAGER = ROOT / "tools/highboy/ui_test_workspace.py"
NOTICE = Path(__file__).read_text().split('"""', 1)[0].split("\n", 1)[1]


class WorkspaceTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="ui-workspace-test-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.temp = self.root / "system temp with spaces"
        self.temp.mkdir()
        self.log = self.root / "calls"
        self.workspaces = []
        self.env = {**os.environ, "TMPDIR": str(self.temp), "TMP": str(self.temp),
                    "TEMP": str(self.temp), "NO_COLOR": "1", "UI_WORKSPACE_CALLS": str(self.log)}
        scripts = self.root / "repo/tools/highboy"
        scripts.mkdir(parents=True)
        for name in ("test_ui.command", "test_colors.sh", "ui_test_workspace.py",
                     "test_workspace.py", "test_workspace.sh"):
            shutil.copyfile(ROOT / "tools/highboy" / name, scripts / name)
        self.runner = scripts / "test_ui.command"
        self.lvgl = self.root / "repo/firmware_p4/managed_components/lvgl__lvgl/CMakeLists.txt"
        self.lvgl.parent.mkdir(parents=True)
        self.lvgl.write_text(NOTICE)
        fake = self.root / "fake.py"
        fake.write_text(NOTICE + """
import os, sys
from pathlib import Path
name=Path(sys.argv[1]).name
with open(os.environ['UI_WORKSPACE_CALLS'],'a') as log: log.write(name+'\\n')
if name=='test_keyboard_ui.py':
 work=Path(sys.argv[2]);work.mkdir(parents=True,exist_ok=True)
 (work/'build').mkdir(exist_ok=True)
 (work/'build/objects.o').write_bytes(b'compiler objects')
 (work/'build/unrelated.png').write_bytes(b'not a screen render')
 (work/'screen').mkdir(exist_ok=True)
 (work/'screen/view.png').write_bytes(b'fixture image')
 (work/'screen/view.ppm').write_bytes(b'fixture ppm')
 (work/'screen/view.ppm.license').write_text('Fixture original notice')
 (work/'screen/source.c').write_text('not retained')
 outside=Path(os.environ['UI_WORKSPACE_CALLS']).parent/'unrelated'
 outside.mkdir(exist_ok=True);(outside/'secret.png').write_bytes(b'outside workspace')
 (work/'linked').symlink_to(outside,target_is_directory=True)
 (work/'screen/linked.png').symlink_to(outside/'secret.png')
if name==os.environ.get('UI_WORKSPACE_FAIL'): sys.exit(7)
""")
        binary = self.root / "bin"
        binary.mkdir()
        shim = binary / "python3"
        shim.write_text("#!/bin/bash\n" + NOTICE +
            'case "$1" in */ui_test_workspace.py|*/test_workspace.py) exec ' + shlex.quote(sys.executable) + ' "$@" ;; esac\n' +
            "exec " + shlex.quote(sys.executable) + " " + shlex.quote(str(fake)) + ' "$@"\n')
        shim.chmod(0o755)
        self.env["PATH"] = str(binary) + os.pathsep + os.environ["PATH"]

    def execute(self, *args, expected=0):
        result = subprocess.run(["/bin/bash", str(self.runner), *map(str, args)], env=self.env,
                                capture_output=True, text=True, timeout=30)
        self.record_workspaces(result.stdout)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        return result

    def record_workspaces(self, output):
        for line in output.splitlines():
            if line.startswith("Temporary UI workspace: "):
                self.workspaces.append(Path(line.split(": ", 1)[1].split(" (removed", 1)[0]))

    def assert_clean(self):
        self.assertEqual(list(self.temp.iterdir()), [])
        for workspace in self.workspaces:
            self.assertFalse(workspace.exists(), workspace)

    def test_success_cleans_compilation_and_renders(self):
        result = self.execute()
        self.assertIn("Temporary UI workspace removed", result.stdout)
        self.assertIn("test_png.py", self.log.read_text())
        self.assertEqual(len(self.workspaces), 1)
        self.assertEqual(self.workspaces[0].parent.resolve(), Path("/tmp").resolve())
        self.assert_clean()

    def test_failure_collects_later_groups_and_cleans(self):
        self.env["UI_WORKSPACE_FAIL"] = "test_keyboard_ui.py"
        result = self.execute(expected=1)
        self.assertIn("1 UI test group(s) failed", result.stderr)
        self.assertIn("test_png.py", self.log.read_text())
        self.assert_clean()

    def test_explicit_workspace_is_retained(self):
        retained = self.root / "retained build"
        retained.mkdir()
        (retained / "caller-owned").write_text("keep")
        self.execute(retained)
        self.assertTrue((retained / "caller-owned").exists())
        self.assertTrue((retained / "build/objects.o").exists())
        self.assert_clean()

    def test_export_only_renders_on_success_and_failure(self):
        for failure in ("", "test_keyboard_ui.py"):
            with self.subTest(failure=failure):
                self.env["UI_WORKSPACE_FAIL"] = failure
                output = self.root / ("renders " + (failure or "success"))
                self.execute("--renders", output, expected=1 if failure else 0)
                files = {str(p.relative_to(output)) for p in output.rglob("*") if p.is_file()}
                self.assertEqual(files, {"screen/view.png", "screen/view.png.license",
                                         "screen/view.ppm", "screen/view.ppm.license"})
                self.assertIn("Copyright (c) 2025 HIGH CODE LLC", (output / "screen/view.png.license").read_text())
                self.assertEqual((output / "screen/view.ppm.license").read_text(), "Fixture original notice")
                self.assertEqual((self.root / "unrelated/secret.png").read_bytes(), b"outside workspace")
                self.assert_clean()

    def test_export_refuses_existing_destination(self):
        output = self.root / "existing"
        output.mkdir()
        (output / "keep").write_text("unchanged")
        self.execute("--renders", output, expected=1)
        self.assertFalse(self.log.exists())
        self.assertEqual((output / "keep").read_text(), "unchanged")
        self.assert_clean()

    def test_export_failure_still_removes_workspace(self):
        parent = self.root / "not a directory"
        parent.write_text("keep")
        self.execute("--renders", parent / "images", expected=1)
        self.assertEqual(parent.read_text(), "keep")
        self.assert_clean()

    def test_dependency_failure_cleans(self):
        self.lvgl.unlink()
        self.execute(expected=2)
        self.assertFalse(self.log.exists())
        self.assert_clean()

    def test_invalid_arguments_and_missing_export_path(self):
        for args in (("--unknown",), ("--renders",), ("one", "two")):
            with self.subTest(args=args):
                result = subprocess.run(["/bin/bash", str(self.runner), *args], env=self.env,
                                        capture_output=True, timeout=15)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(self.log.exists())
                self.assert_clean()

    def test_missing_command_cleans(self):
        result = subprocess.run([sys.executable, str(MANAGER), "--", str(self.root / "absent"),
                                 "{workspace}"], env=self.env, capture_output=True, timeout=15)
        self.record_workspaces(result.stdout.decode())
        self.assertNotEqual(result.returncode, 0)
        self.assert_clean()

    def start_command(self, code, marker):
        process = subprocess.Popen([sys.executable, str(MANAGER), "--", sys.executable, "-c",
                                    code, "{workspace}", str(marker)], env=self.env,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.addCleanup(self.reap, process)
        deadline = time.monotonic() + 10
        while not marker.exists() and time.monotonic() < deadline and process.poll() is None:
            time.sleep(0.02)
        self.assertTrue(marker.exists(), "child fixture did not start")
        self.workspaces.append(Path(marker.read_text()))
        return process

    @staticmethod
    def reap(process):
        if process.poll() is None:
            process.terminate()
        process.communicate(timeout=20)

    def test_interrupts_stop_children_before_removal(self):
        code = """
import signal, subprocess, sys, time
from pathlib import Path
work, marker=map(Path,sys.argv[1:])
child_code='import signal,sys,time; from pathlib import Path; signal.signal(signal.SIGTERM,lambda *_:sys.exit(0)); signal.signal(signal.SIGINT,lambda *_:sys.exit(0)); Path(sys.argv[1]).write_text("ready"); time.sleep(60)'
child=subprocess.Popen([sys.executable,'-c',child_code,str(work/'ready')])
def stop(*_):
 child.wait(timeout=3)
 marker.with_suffix('.stopped').write_text(str(work.exists()))
 sys.exit(0)
signal.signal(signal.SIGTERM,stop);signal.signal(signal.SIGINT,stop)
while not (work/'ready').exists():time.sleep(.01)
marker.write_text(str(work))
time.sleep(60)
"""
        for sig in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(signal=sig):
                marker = self.root / ("signal-" + str(sig))
                process = self.start_command(code, marker)
                process.send_signal(sig)
                stdout, stderr = process.communicate(timeout=20)
                self.assertEqual(process.returncode, 128 + sig, stdout + stderr)
                self.assertEqual(marker.with_suffix(".stopped").read_text(), "True")
                self.assertFalse(Path(marker.read_text()).exists())
                self.assert_clean()

    def test_parallel_runs_keep_separate_ownership(self):
        code = """
import sys,time
from pathlib import Path
work,marker=map(Path,sys.argv[1:]);marker.write_text(str(work))
while not marker.with_suffix('.finish').exists():time.sleep(.02)
"""
        first_marker, second_marker = self.root / "first", self.root / "second"
        first = self.start_command(code, first_marker)
        second = self.start_command(code, second_marker)
        first_path, second_path = Path(first_marker.read_text()), Path(second_marker.read_text())
        self.assertNotEqual(first_path, second_path)
        first_marker.with_suffix(".finish").touch()
        first.communicate(timeout=10)
        self.assertEqual(first.returncode, 0)
        self.assertFalse(first_path.exists())
        self.assertTrue(second_path.exists())
        second_marker.with_suffix(".finish").touch()
        second.communicate(timeout=10)
        self.assertEqual(second.returncode, 0)
        self.assert_clean()

    def test_ignored_termination_is_bounded(self):
        code = """
import signal,sys,time
from pathlib import Path
signal.signal(signal.SIGTERM,signal.SIG_IGN)
Path(sys.argv[2]).write_text(sys.argv[1])
time.sleep(60)
"""
        marker = self.root / "stubborn"
        process = self.start_command(code, marker)
        process.terminate()
        stdout, stderr = process.communicate(timeout=15)
        self.assertEqual(process.returncode, 128 + signal.SIGTERM, stdout + stderr)
        self.assertFalse(Path(marker.read_text()).exists())
        self.assert_clean()

    def test_background_child_is_stopped_on_normal_exit(self):
        code = """
import subprocess,sys,time
from pathlib import Path
work,marker=map(Path,sys.argv[1:])
child_code='import signal,sys,time; from pathlib import Path; signal.signal(signal.SIGTERM,lambda *_:sys.exit(0)); Path(sys.argv[1]).write_text("ready"); time.sleep(60)'
subprocess.Popen([sys.executable,'-c',child_code,str(work/'ready')])
while not (work/'ready').exists():time.sleep(.01)
marker.write_text(str(work))
"""
        marker = self.root / "background"
        process = self.start_command(code, marker)
        stdout, stderr = process.communicate(timeout=15)
        self.assertEqual(process.returncode, 0, stdout + stderr)
        self.assertFalse(Path(marker.read_text()).exists())
        self.assert_clean()


if __name__ == "__main__":
    unittest.main()
