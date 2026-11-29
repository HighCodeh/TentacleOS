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

"""Test formatter discovery and setup failure handling without formatting sources."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import formatter


class FormatterTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="highboy-formatter-")
        self.addCleanup(self.temp.cleanup)
        self.environment = Path(self.temp.name) / "tools with spaces"
        self.local = self.environment / "bin" / "clang-format"
        self.patcher = patch.object(formatter, "environment_path", return_value=self.environment)
        self.patcher.start()
        self.addCleanup(self.patcher.stop)

    def binary(self, path, version):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f"#!/bin/sh\nprintf 'clang-format version {version}\\n'\n")
        path.chmod(0o755)
        return str(path)

    def test_local_installation_without_path(self):
        self.binary(self.local, formatter.VERSION)
        with patch.object(formatter.shutil, "which", return_value=None):
            self.assertEqual(formatter.resolve_formatter(), str(self.local))

    def test_exact_version_path_fallback(self):
        self.binary(self.local, "18.1.0")
        external = self.binary(Path(self.temp.name)/"external", formatter.VERSION)
        with patch.object(formatter.shutil, "which", return_value=external):
            self.assertEqual(formatter.resolve_formatter(), external)

    def test_missing_and_incompatible_versions(self):
        with patch.object(formatter.shutil, "which", return_value=None):
            with self.assertRaisesRegex(SystemExit, r"Run ./tools/setup.sh"):
                formatter.resolve_formatter()
            self.binary(self.local, "22.1.50")
            with self.assertRaisesRegex(SystemExit, r"Run ./tools/setup.sh"):
                formatter.resolve_formatter()

    def test_nonexecutable_installation(self):
        self.binary(self.local, formatter.VERSION)
        self.local.chmod(0o644)
        self.assertIsNone(formatter.version_of(self.local))

    def test_setup_is_idempotent(self):
        self.binary(self.local, formatter.VERSION)
        with patch.object(formatter.venv, "EnvBuilder") as builder:
            formatter.install_formatter()
            formatter.install_formatter()
            builder.assert_not_called()

    def test_setup_pins_package_and_validates(self):
        with patch.object(formatter, "version_of", side_effect=[None, formatter.VERSION]), \
             patch.object(formatter.venv, "EnvBuilder") as builder, \
             patch.object(formatter.subprocess, "run") as run:
            formatter.install_formatter()
            builder.assert_called_once_with(with_pip=True)
            builder.return_value.create.assert_called_once_with(self.environment)
            run.assert_called_once_with(
                [str(self.environment/"bin"/"python"), "-m", "pip",
                 "--disable-pip-version-check", "install", "clang-format==22.1.5"], check=True)

    def test_setup_failure_has_actionable_error(self):
        with patch.object(formatter, "version_of", return_value=None), \
             patch.object(formatter.venv, "EnvBuilder") as builder:
            builder.return_value.create.side_effect = OSError("venv unavailable")
            with self.assertRaisesRegex(SystemExit, "rerun ./tools/setup.sh"):
                formatter.install_formatter()
        with patch.object(formatter, "version_of", return_value=None), \
             patch.object(formatter.venv, "EnvBuilder"), \
             patch.object(formatter.subprocess, "run", side_effect=subprocess.CalledProcessError(1,"pip")):
            with self.assertRaisesRegex(SystemExit, "rerun ./tools/setup.sh"):
                formatter.install_formatter()

    def test_setup_rejects_invalid_installed_binary(self):
        with patch.object(formatter, "version_of", return_value="18.1.0"), \
             patch.object(formatter.venv, "EnvBuilder"), \
             patch.object(formatter.subprocess, "run"):
            with self.assertRaisesRegex(SystemExit, "failed validation"):
                formatter.install_formatter()


if __name__ == "__main__":
    unittest.main()
