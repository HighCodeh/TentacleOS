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

"""Run an offline test command in an owned /tmp workspace."""
import argparse
import math
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

PLACEHOLDER = "{workspace}"
STOP_TIMEOUT = 5
STOP_GRACE_ENV = "HIGHBOY_TEST_STOP_GRACE"
GROUP_RECHECK_SECONDS = 0.02


def _check_or_signal_group(process, signum):
    try:
        os.killpg(process.pid, signum)
    except PermissionError:
        if sys.platform != "darwin" or process.returncode is None:
            raise
        # Darwin may report EPERM while the last group member exits. Never resend a signal.
        time.sleep(GROUP_RECHECK_SECONDS)
        os.killpg(process.pid, 0)
        raise


def signal_group(process, signum):
    try:
        _check_or_signal_group(process, signum)
        return True
    except ProcessLookupError:
        return False


def group_exists(process):
    return signal_group(process, 0)


def run(command, *, prefix="highboy-tests.", label="test", on_exit=None):
    if os.name != "posix" or not (sys.platform == "darwin" or sys.platform.startswith("linux")):
        raise ValueError("The test toolchain requires macOS/Linux; on Windows use WSL and its /tmp.")
    if not command:
        raise ValueError("a test command is required after --")
    stop_timeout = float(os.environ.get(STOP_GRACE_ENV, STOP_TIMEOUT))
    if not math.isfinite(stop_timeout) or not 0 < stop_timeout <= STOP_TIMEOUT:
        raise ValueError(f"{STOP_GRACE_ENV} must be finite, positive and at most {STOP_TIMEOUT}")
    interrupted = 0
    stop_at = None
    process = None

    def interrupt(signum, _frame):
        nonlocal interrupted, stop_at
        if not interrupted:
            interrupted, stop_at = signum, time.monotonic() + stop_timeout
        if process is not None:
            signal_group(process, signum)

    previous = {sig: signal.signal(sig, interrupt) for sig in (signal.SIGINT, signal.SIGTERM)}
    try:
        with tempfile.TemporaryDirectory(prefix=prefix, dir="/tmp") as temporary:
            workspace = Path(temporary)
            print(f"Temporary {label} workspace: {workspace} (removed when the runner exits)", flush=True)
            arguments = [argument.replace(PLACEHOLDER, str(workspace)) for argument in command]
            result = 1
            try:
                if interrupted:
                    return 128 + interrupted
                environment = {**os.environ, "HIGHBOY_TEST_WORKSPACE": str(workspace),
                               "TMPDIR": str(workspace), "TMP": str(workspace),
                               "TEMP": str(workspace),
                               STOP_GRACE_ENV: str(stop_timeout / 2)}
                process = subprocess.Popen(arguments, env=environment, start_new_session=True)
                if interrupted:
                    signal_group(process, interrupted)
                while True:
                    try:
                        result = process.wait(timeout=0.1)
                        break
                    except subprocess.TimeoutExpired:
                        if stop_at is not None and time.monotonic() >= stop_at:
                            signal_group(process, signal.SIGKILL)
                result = result if result >= 0 else 128 - result
            finally:
                if process is not None:
                    signal_group(process, signal.SIGTERM)
                    # Nested owners must finish before their parent can kill this group.
                    deadline = stop_at if stop_at is not None else time.monotonic() + stop_timeout
                    while group_exists(process) and time.monotonic() < deadline:
                        process.poll()
                        time.sleep(0.05)
                    if group_exists(process):
                        signal_group(process, signal.SIGKILL)
                    process.wait(timeout=STOP_TIMEOUT)
                    process = None
                if on_exit is not None:
                    on_exit(workspace)
            if interrupted:
                result = 128 + interrupted
        print(f"Temporary {label} workspace removed.", flush=True)
        return result
    finally:
        for sig, handler in previous.items():
            signal.signal(sig, handler)



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", nargs=argparse.REMAINDER,
                        help="command after --; optional {workspace} arguments expand to its directory")
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    try:
        return run(command)
    except (OSError, ValueError) as error:
        print(f"Test workspace failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
