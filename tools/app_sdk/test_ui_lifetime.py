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

"""Exercise production canvas and teardown against deterministic UI preemption."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    source = (ROOT / "firmware_p4/components/Service/app_runtime/tos_api_ui.c").read_text()
    selected = [
        "static ui_session_t *session_for(void *task)",
        "static ui_session_t *session_self(void)",
        "static void invalidate_all(ui_session_t *s)",
        "void tos_ui_app_teardown(void *task)",
        "static esp_err_t u_canvas_blit(",
    ]
    with tempfile.TemporaryDirectory(prefix="highboy-ui-lifetime-") as temporary:
        directory = Path(temporary)
        notice = source[:source.index("// UI subsystem")]
        (directory / "ui_lifetime_production.inc").write_text(
            notice + "\n\n".join(function(source, signature) for signature in selected) + "\n")
        executable = directory / "test_ui_lifetime"
        subprocess.run([
            *shlex.split(os.environ.get("CC", "clang")), "-std=c11", "-Wall", "-Wextra",
            "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-I", str(directory),
            str(ROOT / "tools/app_sdk/tests/test_ui_lifetime.c"), "-o", str(executable),
        ], check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=30)


if __name__ == "__main__":
    main()
