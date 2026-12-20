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

"""Own a disposable UI build workspace and optionally export only its renders."""
import argparse
import os
from pathlib import Path
import shutil
import sys

from test_workspace import PLACEHOLDER, run as run_workspace

RENDER_SUFFIXES = {".png", ".ppm", ".bmp", ".pgm"}
NOTICE = "\n".join(line.removeprefix("# ").removeprefix("#") for line in
                   Path(__file__).read_text().split('"""', 1)[0].splitlines()[1:]).strip() + "\n"


def export_renders(workspace, destination):
    destination.mkdir(parents=True, exist_ok=False)
    count = 0
    for directory, directories, files in os.walk(workspace, followlinks=False):
        parent = Path(directory)
        directories[:] = [name for name in directories if name not in ("build", "stubs")
                          and not (parent / name).is_symlink()]
        for name in files:
            source = parent / name
            if source.suffix.lower() not in RENDER_SUFFIXES or source.is_symlink() or not source.is_file():
                continue
            target = destination / source.relative_to(workspace)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
            sidecar = source.with_name(source.name + ".license")
            if sidecar.is_file() and not sidecar.is_symlink():
                shutil.copyfile(sidecar, target.with_name(target.name + ".license"))
            else:
                target.with_name(target.name + ".license").write_text(NOTICE)
            count += 1
    print(f"UI renders: {destination} ({count} files; no build objects retained)", flush=True)


def run(command, renders=None):
    if not command or not any(PLACEHOLDER in argument for argument in command):
        raise ValueError("command must include a {workspace} argument")
    if renders is not None:
        renders = Path(renders).expanduser().absolute()
        if renders.exists() or renders.is_symlink():
            raise FileExistsError(f"render destination already exists: {renders}")
    export = (lambda workspace: export_renders(workspace, renders)) if renders is not None else None
    return run_workspace(command, prefix="highboy-ui.", label="UI", on_exit=export)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--renders", type=Path, help="new destination for retained images only")
    parser.add_argument("command", nargs=argparse.REMAINDER,
                        help="command after --; {workspace} expands to the temporary directory")
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    try:
        return run(command, args.renders)
    except (OSError, ValueError) as error:
        print(f"UI workspace failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
