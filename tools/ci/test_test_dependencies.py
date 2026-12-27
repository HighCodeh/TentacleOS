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

"""Dependency failures must stop the gate without attempting installation."""
import contextlib
import importlib.util
import io
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("test_dependencies", ROOT / "tools/highboy/test_dependencies.py")
checker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(checker)


class DependencyTests(unittest.TestCase):
    def check(self, missing_module=None, native_failure=False, missing_tool=None):
        def load(name):
            if name == missing_module:
                raise ImportError("missing fixture dependency")
        output, errors = io.StringIO(), io.StringIO()
        with patch.object(checker.importlib, "import_module", side_effect=load), \
             patch.object(checker.shutil, "which", side_effect=lambda name: None if name == missing_tool else "/bin/"+name), \
             patch.object(checker.subprocess, "run", return_value=SimpleNamespace(returncode=int(native_failure))), \
             contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            status = checker.main()
        return status, output.getvalue(), errors.getvalue()

    def test_environment_selection(self):
        with tempfile.TemporaryDirectory(prefix="highboy-test-environment-") as directory:
            work = Path(directory)
            subprocess.run(["git", "init", "-q", str(work)], check=True)
            scripts = work / "tools/highboy"
            scripts.mkdir(parents=True)
            source = scripts / "test_environment.sh"
            shutil.copyfile(ROOT / "tools/highboy/test_environment.sh", source)
            unrelated = work / "other/bin"
            unrelated.mkdir(parents=True)
            project = work / ".git/highboy-tools/tests/bin"
            project.mkdir(parents=True)
            for binary in (unrelated / "python3", project / "python3"):
                binary.write_text("#!/bin/sh\nexit 0\n")
                binary.chmod(0o755)
            environment = {**os.environ, "PATH": str(unrelated)+os.pathsep+os.environ["PATH"],
                           "VIRTUAL_ENV": str(unrelated.parent)}
            for is_prepared in (True, False):
                if not is_prepared:
                    (project / "python3").unlink()
                result = subprocess.run(["bash", "-c", 'source "$1"; command -v python3',
                                         "test", str(source)], env=environment,
                                        capture_output=True, text=True, check=True, timeout=30)
                expected = project if is_prepared else unrelated
                self.assertEqual(Path(result.stdout.strip()).resolve(), (expected / "python3").resolve())

    def test_available(self):
        self.assertEqual(self.check()[0], 0)

    def test_each_python_dependency(self):
        for module, package in checker.MODULES.items():
            with self.subTest(module=module):
                status, output, errors = self.check(missing_module=module)
                self.assertEqual(status, 1)
                self.assertIn(package, errors)
                self.assertNotIn("dependencies available", output)

    def test_native_libraries(self):
        status, _, errors = self.check(native_failure=True)
        self.assertEqual(status, 1)
        self.assertIn("libsodium", errors)
        self.assertIn("openssl", errors)

    def test_missing_pkg_config(self):
        self.assertEqual(self.check(missing_tool="pkg-config")[0], 1)


if __name__ == "__main__":
    unittest.main()
