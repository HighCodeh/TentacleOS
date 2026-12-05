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

"""Mirror one selected Mac window to ScreenView.hb over authenticated BLE.

Use --list-windows, then --window ID [--device NAME_OR_ADDRESS]. Screen Recording
permission is needed only for listing/capture. --build-helper and --help do not
capture or connect. HB_PSK, --psk-file, or a hidden terminal prompt supplies the
64-hex-digit PSK; never place it in a command-line argument.
"""

import argparse
import asyncio
from dataclasses import dataclass
import getpass
import hashlib
import json
import math
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

CATEGORY = 0x7D
SYSTEM_CATEGORY = 0x00
APP_LIST, APP_START = 0x54, 0x56
APP_NAME = "ScreenView"
# tos_api.h: TOS_CAP_UI and TOS_CAP_HOSTLINK; never grant capabilities here.
APP_CAPABILITIES = (1 << 5) | (1 << 6)
INFO, BEGIN, TILE, COMMIT, ABORT = range(5)
TYPE_CMD, TYPE_RESP = 1, 2
STATUS_OK, STATUS_BUSY, STATUS_INVALID = 0, 1, 4
ACK = struct.Struct("<IBBBBhhIIII")
TILE_SIZE = (32, 16)
SIZES = {"normal": (160, 96), "high": (320, 192)}
REQUEST_TIMEOUT = 6.0
BUSY_ATTEMPTS = 4
BUSY_DELAY = 0.1
CAPTURE_TIMEOUT = 15.0
APP_READY_TIMEOUT = 6.0
RENDER_TIMEOUT = 6.0
MAX_HEADER = 4096
MAX_U32 = 0xFFFFFFFF
HELPER_SOURCE = Path(__file__).with_name("screen_capture.swift")
DEFAULT_PSK_PATH = Path(__file__).resolve().parents[2] / ".highboy-pc-monitor.psk"


class ProtocolError(RuntimeError):
    pass


class Rejected(ProtocolError):
    def __init__(self, op, status):
        super().__init__(f"ScreenView rejected operation {op} (status {status})")
        self.op, self.status = op, status


class ControlsChanged(Exception):
    pass


@dataclass(frozen=True)
class State:
    token: int
    version: int
    paused: int
    zoom: int
    reserved: int
    pan_x: int
    pan_y: int
    committed: int
    assembling: int
    revision: int
    rendered: int

    @classmethod
    def parse(cls, data):
        if len(data) != ACK.size:
            raise ProtocolError("ScreenView ACK has an invalid length")
        value = cls(*ACK.unpack(data))
        if (value.version != 1 or value.reserved != 0 or value.paused not in (0, 1)
                or value.zoom not in (0, 1, 2) or not -1000 <= value.pan_x <= 1000
                or not -1000 <= value.pan_y <= 1000 or value.token == 0):
            raise ProtocolError("ScreenView ACK has invalid fields")
        return value

    def controls(self):
        return self.paused, self.zoom, self.pan_x, self.pan_y, self.revision


class Protocol:
    """One outstanding authenticated request; unrelated/stale replies never ACK it."""

    def __init__(self, link):
        self.link = link
        self.token = 0
        self.state = None

    def request(self, op, payload=b"", timeout=REQUEST_TIMEOUT):
        for attempt in range(BUSY_ATTEMPTS):
            if self.token == MAX_U32:
                raise ProtocolError("Request token space exhausted; reconnect")
            self.token += 1
            token = self.token
            self.link._send(TYPE_CMD, CATEGORY, op, struct.pack("<I", token) + payload,
                            authed=True)
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                frame = self.link._read_frame(deadline)
                if frame is None:
                    raise TimeoutError(f"ScreenView operation {op} was not acknowledged")
                body = self.link._body(frame)
                if body[:3] != bytes((TYPE_RESP, CATEGORY, op)):
                    continue
                if len(body) < 4:
                    raise ProtocolError("Truncated ScreenView response")
                status = body[3]
                if status == STATUS_BUSY:
                    break
                if status != STATUS_OK:
                    raise Rejected(op, status)
                state = State.parse(body[4:])
                if state.token != token:
                    continue
                self.state = state
                return state
            else:
                raise TimeoutError(f"ScreenView operation {op} was not acknowledged")
            if attempt + 1 < BUSY_ATTEMPTS:
                time.sleep(BUSY_DELAY)
        raise Rejected(op, STATUS_BUSY)


def builtin_request(link, op, payload=b""):
    for attempt in range(BUSY_ATTEMPTS):
        link._send(TYPE_CMD, SYSTEM_CATEGORY, op, payload, authed=True)
        deadline = time.monotonic() + REQUEST_TIMEOUT
        while time.monotonic() < deadline:
            frame = link._read_frame(deadline)
            if frame is None:
                raise TimeoutError(f"App manager operation {op} was not acknowledged")
            body = link._body(frame)
            if body[:3] != bytes((TYPE_RESP, SYSTEM_CATEGORY, op)):
                continue
            if len(body) < 4:
                raise ProtocolError("Truncated app manager response")
            if body[3] == STATUS_BUSY:
                break
            if body[3] != STATUS_OK:
                raise Rejected(op, body[3])
            return body[4:]
        else:
            raise TimeoutError(f"App manager operation {op} was not acknowledged")
        if attempt + 1 < BUSY_ATTEMPTS:
            time.sleep(BUSY_DELAY)
    raise Rejected(op, STATUS_BUSY)


def parse_apps(data):
    if not data:
        raise ProtocolError("Empty app manager list")
    rows, offset = {}, 1
    for _ in range(data[0]):
        if offset + 6 > len(data):
            raise ProtocolError("Truncated app manager list")
        running, granted, length = struct.unpack_from("<BIB", data, offset)
        offset += 6
        if running not in (0, 1) or not 1 <= length <= 15 or offset + length > len(data):
            raise ProtocolError("Invalid app manager entry")
        name = data[offset:offset + length].decode("utf-8", errors="strict")
        offset += length
        if name in rows:
            raise ProtocolError("Duplicate app manager entry")
        rows[name] = (running, granted)
    if offset != len(data):
        raise ProtocolError("Unexpected bytes after app manager list")
    return rows


def ensure_app(protocol):
    apps = parse_apps(builtin_request(protocol.link, APP_LIST))
    if APP_NAME not in apps:
        raise RuntimeError("Install ScreenView.hb on Highboy before starting the Mac sender")
    running, granted = apps[APP_NAME]
    if granted & APP_CAPABILITIES != APP_CAPABILITIES:
        raise RuntimeError("ScreenView needs UI and Host Link permission. Approve its installed "
                           "capabilities on Highboy/the Companion, then retry; no grant was changed.")
    if not running:
        try:
            data = builtin_request(protocol.link, APP_START, APP_NAME.encode("ascii"))
        except Rejected as error:
            if error.status == STATUS_INVALID:
                raise RuntimeError("Approve ScreenView's installed capabilities before starting it") from None
            raise
        if data:
            raise ProtocolError("Unexpected APP_START response data")
    deadline = time.monotonic() + APP_READY_TIMEOUT
    while time.monotonic() < deadline:
        try:
            return protocol.request(INFO, timeout=min(1.0, deadline - time.monotonic()))
        except Rejected as error:
            if error.status not in (STATUS_BUSY, 3):
                raise
        time.sleep(BUSY_DELAY)
    raise TimeoutError("ScreenView started but did not register its viewer; open it and retry")


def wait_rendered(protocol, frame_id, stop):
    deadline = time.monotonic() + RENDER_TIMEOUT
    while not stop.is_set() and time.monotonic() < deadline:
        state = protocol.request(INFO, timeout=min(1.0, deadline - time.monotonic()))
        if state.rendered == frame_id:
            return True
        if state.committed != frame_id:
            raise ProtocolError("Committed frame changed before display acknowledgement")
        stop.wait(BUSY_DELAY)
    if stop.is_set():
        return False
    raise TimeoutError(f"Frame {frame_id} committed but display acknowledgement timed out")


def packbits(data):
    out = bytearray()
    offset = 0
    while offset < len(data):
        run = 1
        while run < 128 and offset + run < len(data) and data[offset + run] == data[offset]:
            run += 1
        if run >= 3:
            out.extend((0x80 | (run - 1), data[offset]))
            offset += run
            continue
        start = offset
        offset += run
        while offset < len(data) and offset - start < 128:
            if offset + 2 < len(data) and data[offset] == data[offset + 1] == data[offset + 2]:
                break
            offset += 1
        out.append(offset - start - 1)
        out.extend(data[start:offset])
    return bytes(out)


def changed_tiles(pixels, previous, size):
    width, height = size
    if size not in SIZES.values() or len(pixels) != width * height:
        raise ValueError("Invalid RGB332 frame dimensions/length")
    if previous is not None and len(previous) != len(pixels):
        raise ValueError("Invalid delta base length")
    for y in range(0, height, TILE_SIZE[1]):
        for x in range(0, width, TILE_SIZE[0]):
            tile_width, tile_height = min(TILE_SIZE[0], width - x), min(TILE_SIZE[1], height - y)
            starts = [(y + row) * width + x for row in range(tile_height)]
            data = b"".join(pixels[start:start + tile_width] for start in starts)
            if previous is not None and all(
                    pixels[start:start + tile_width] == previous[start:start + tile_width]
                    for start in starts):
                continue
            encoded = packbits(data)
            codec = int(len(encoded) < len(data))
            yield (x, y, tile_width, tile_height), codec, encoded if codec else data


class Sender:
    def __init__(self, protocol, size):
        self.protocol, self.size = protocol, size
        self.previous = None
        self.committed = 0
        self.controls = None
        self.next_id = 1
        self.pending = 0

    def _check(self, state, controls):
        if state.paused or state.controls() != controls:
            raise ControlsChanged
        if state.assembling != self.pending or state.committed != self.base:
            raise ProtocolError("ScreenView candidate/base changed unexpectedly")

    def abort(self):
        if self.pending:
            pending, self.pending = self.pending, 0
            state = self.protocol.request(ABORT, struct.pack("<I", pending))
            if state.assembling != 0:
                raise ProtocolError("ScreenView did not abort the pending frame")

    def send(self, pixels, state):
        if self.size not in SIZES.values() or len(pixels) != self.size[0] * self.size[1]:
            raise ValueError("Invalid RGB332 frame dimensions/length")
        controls = state.controls()
        if state.paused:
            return False
        if state.committed != self.committed or controls != self.controls:
            self.previous = None
        if self.previous == pixels:
            return False
        self.base = self.committed if self.previous is not None else 0
        frame_id = self.next_id
        if frame_id == state.committed:
            frame_id = frame_id % MAX_U32 + 1
        self.next_id = frame_id % MAX_U32 + 1
        self.pending = frame_id
        # A keyframe clears only the candidate; the old committed image stays visible.
        committed_before = state.committed
        try:
            try:
                reply = self.protocol.request(BEGIN, struct.pack(
                    "<IIHH", frame_id, self.base, *self.size))
            except Rejected as error:
                if error.status != STATUS_INVALID or self.base == 0:
                    raise
                self.previous, self.base = None, 0
                fresh = self.protocol.request(INFO)
                if fresh.controls() != controls:
                    raise ControlsChanged
                committed_before = fresh.committed
                reply = self.protocol.request(BEGIN, struct.pack(
                    "<IIHH", frame_id, 0, *self.size))
            self.base = committed_before
            self._check(reply, controls)
            for rect, codec, data in changed_tiles(pixels, self.previous, self.size):
                request = struct.pack("<IHHHHB3x", frame_id, *rect, codec) + data
                self._check(self.protocol.request(TILE, request), controls)
            reply = self.protocol.request(COMMIT, struct.pack(
                "<II", frame_id, zlib.crc32(pixels)))
            if reply.committed != frame_id or reply.assembling != 0:
                raise ProtocolError("ScreenView COMMIT did not publish the requested frame")
            self.pending = 0
            self.previous, self.committed, self.controls = pixels, frame_id, controls
            if reply.controls() != controls:
                self.previous = None
            return True
        except Rejected as error:
            if error.status in (STATUS_BUSY, STATUS_INVALID) and error.op in (BEGIN, TILE, COMMIT):
                fresh = self.protocol.request(INFO)
                if fresh.paused or fresh.controls() != controls:
                    # Local controls invalidate the candidate before replying to TILE/COMMIT.
                    if fresh.assembling == 0:
                        self.pending = 0
                    self.previous = None
                    raise ControlsChanged from None
            raise
        finally:
            if self.pending:
                try:
                    self.abort()
                except (OSError, RuntimeError, TimeoutError):
                    # Preserve the original transaction failure; never advance the delta base.
                    self.pending = 0
                self.previous = None
                self.committed = committed_before


def helper_binary():
    return Path.home() / "Library/Caches/HighBoyScreenView/screen_capture"


def build_helper(destination=None):
    if sys.platform != "darwin":
        raise RuntimeError("The window capture helper requires macOS 14 or newer")
    destination = Path(destination or helper_binary())
    digest = hashlib.sha256(HELPER_SOURCE.read_bytes()).hexdigest()
    stamp = destination.with_suffix(".source-sha256")
    if destination.is_file() and stamp.is_file() and stamp.read_text().strip() == digest:
        return destination
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        output = Path(temp) / "screen_capture"
        subprocess.run(["xcrun", "swiftc", "-parse-as-library", "-O", str(HELPER_SOURCE),
                        "-o", str(output)], check=True, timeout=120)
        os.replace(output, destination)
    stamp.write_text(digest + "\n")
    notice = "\n".join(HELPER_SOURCE.read_text().splitlines()[:14]) + "\n"
    destination.with_name(destination.name + ".license").write_text(notice)
    stamp.with_name(stamp.name + ".license").write_text(notice)
    return destination


class Capture:
    def __init__(self, helper, window):
        self.process = subprocess.Popen([str(helper), "--window", str(window)],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        try:
            if self._header().get("ready") != window:
                raise RuntimeError("Capture helper did not select the requested window")
        except BaseException:
            self.close()
            raise

    def _read(self, length, deadline):
        data = bytearray()
        descriptor = self.process.stdout.fileno()
        while len(data) < length:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([descriptor], [], [], remaining)[0]:
                raise TimeoutError("Window capture helper timed out")
            chunk = os.read(descriptor, length - len(data))
            if not chunk:
                raise RuntimeError("Window capture helper stopped")
            data.extend(chunk)
        return bytes(data)

    def _header(self):
        data, deadline = bytearray(), time.monotonic() + CAPTURE_TIMEOUT
        while len(data) < MAX_HEADER:
            byte = self._read(1, deadline)
            if byte == b"\n":
                header = json.loads(data)
                if not isinstance(header, dict) or header.get("error"):
                    raise RuntimeError("Window capture failed; check permission/window availability")
                return header
            data.extend(byte)
        raise ProtocolError("Capture helper header exceeded limit")

    def frame(self, size, state):
        request = dict(op="capture", width=size[0], height=size[1], zoom=state.zoom,
                       pan_x=state.pan_x, pan_y=state.pan_y)
        self.process.stdin.write(json.dumps(request).encode() + b"\n")
        header = self._header()
        if header != {"bytes": size[0] * size[1], "width": size[0], "height": size[1]}:
            raise ProtocolError("Invalid capture frame header")
        return self._read(size[0] * size[1], time.monotonic() + CAPTURE_TIMEOUT)

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=2)
        for pipe in (self.process.stdin, self.process.stdout):
            if pipe:
                pipe.close()


def read_psk(path=None):
    value = os.environ.get("HB_PSK")
    if path:
        value = Path(path).read_text().strip()
    elif value is None and DEFAULT_PSK_PATH.is_file():
        value = "".join(line.strip() for line in DEFAULT_PSK_PATH.read_text().splitlines()
                        if not line.lstrip().startswith("#"))
    if value is None:
        if not sys.stdin.isatty():
            raise ValueError("Provide HB_PSK or --psk-file for noninteractive use")
        value = getpass.getpass("Highboy PSK (hidden): ")
    try:
        key = bytes.fromhex(value)
    except ValueError:
        raise ValueError("PSK must contain exactly 64 hexadecimal digits") from None
    if len(key) != 32:
        raise ValueError("PSK must contain exactly 64 hexadecimal digits")
    return key


def list_windows(helper):
    result = subprocess.run([str(helper), "--list"], stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, timeout=CAPTURE_TIMEOUT)
    if result.returncode:
        raise RuntimeError("Cannot list windows. Allow Screen Recording for this terminal/helper "
                           "in System Settings > Privacy & Security, then reopen it and retry.")
    rows = json.loads(result.stdout)
    if not isinstance(rows, list) or not all(isinstance(row, dict) and
            all(key in row for key in ("id", "app", "title", "width", "height")) for row in rows):
        raise ProtocolError("Capture helper returned an invalid window list")
    return rows


def show_windows(rows):
    for window in rows:
        app = str(window["app"]).encode("unicode_escape").decode("ascii")
        title = str(window["title"]).encode("unicode_escape").decode("ascii")
        print(f"{window['id']:>8}  {app} — {title} ({window['width']}x{window['height']})")


def select_window(helper):
    while True:
        rows = list_windows(helper)
        show_windows(rows)
        if not rows:
            print("No available windows. Open the window you want to share.")
        valid = {row["id"] for row in rows}
        while True:
            answer = input("Window ID, R to refresh, or Q to cancel: ").strip().casefold()
            if answer == "q":
                raise KeyboardInterrupt
            if answer == "r":
                break
            if answer.isdecimal() and int(answer) in valid:
                return int(answer)
            print("Choose one of the listed window IDs, R or Q.")


def link_from_stream(stream):
    from cli import Link
    link = Link.__new__(Link)
    link.ser, link.buf = stream, bytearray()
    link.rx_counter = link.k_a2d = link.k_d2a = None
    link.tx_counter = 0
    return link


def session(config, stream, psk, stop):
    link = link_from_stream(stream)
    capture = None
    sender = Sender(Protocol(link), SIZES[config.quality])
    sent = 0
    try:
        link.handshake(psk)
        ensure_app(sender.protocol)
        print("Authenticated; ScreenView ready. Ctrl-C stops sharing.", flush=True)
        while not stop.is_set() and (config.frames == 0 or sent < config.frames):
            state = sender.protocol.request(INFO)
            if state.paused:
                stop.wait(config.interval)
                continue
            if capture is None:
                capture = Capture(config.helper, config.window)
            pixels = capture.frame(sender.size, state)
            if stop.is_set():
                break
            # A slow capture must not override a pause or zoom applied in the meantime.
            current = sender.protocol.request(INFO)
            if current.controls() != state.controls():
                continue
            try:
                if sender.send(pixels, current):
                    print(f"Frame {sender.committed} committed; waiting for display.", flush=True)
                    if not wait_rendered(sender.protocol, sender.committed, stop):
                        break
                    sent += 1
                    print(f"Frame {sender.committed} displayed ({sender.size[0]}x{sender.size[1]})",
                          flush=True)
            except ControlsChanged:
                continue
            stop.wait(config.interval)
    finally:
        try:
            if capture is not None:
                capture.close()
        finally:
            link.close()


async def run_ble(config, psk):
    from bleak import BleakClient, BleakScanner
    from pc_monitor_ble import BleStream, SERVICE_UUID, TX_UUID, matching_devices
    print("Open Bluetooth > Companion on Highboy. Scanning for its BLE service...", flush=True)
    found = await BleakScanner.discover(timeout=10, return_adv=True, service_uuids=[SERVICE_UUID])
    candidates = matching_devices(found, config.device)
    if len(candidates) != 1:
        raise ValueError("Select one Highboy using --device NAME_OR_ADDRESS; "
                         f"{len(candidates)} matching devices found")
    device = candidates[0][0]
    stop, stream = threading.Event(), None
    def disconnected(_client):
        stop.set()
        if stream is not None:
            stream.close()
    async with BleakClient(device, disconnected_callback=disconnected, timeout=20) as client:
        stream = BleStream(client, asyncio.get_running_loop())
        await client.start_notify(TX_UUID, stream.notify)
        await asyncio.sleep(1)
        worker = asyncio.create_task(asyncio.to_thread(session, config, stream, psk, stop))
        try:
            await asyncio.shield(worker)
        finally:
            stop.set()
            stream.close()
            try:
                await asyncio.wait_for(asyncio.shield(worker), CAPTURE_TIMEOUT + 3)
            except (asyncio.CancelledError, asyncio.TimeoutError, OSError, RuntimeError):
                pass


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list-windows", action="store_true")
    parser.add_argument("--build-helper", action="store_true")
    parser.add_argument("--window", type=int, help="exact window ID from --list-windows")
    parser.add_argument("--device", help="exact BLE device name or address")
    parser.add_argument("--psk-file", type=Path)
    parser.add_argument("--quality", choices=SIZES, default="normal")
    parser.add_argument("--interval", type=float, default=0.25,
                        help="delay after each transfer/keepalive, 0.1..1 seconds; no FPS guarantee")
    parser.add_argument("--frames", type=int, default=0, help="stop after N commits; 0 runs until Ctrl-C")
    config = parser.parse_args(argv)
    if (not math.isfinite(config.interval) or not 0.1 <= config.interval <= 1
            or config.frames < 0 or (config.window is not None and not 0 < config.window <= MAX_U32)):
        parser.error("Invalid interval, frame count, or window ID")
    if not (config.list_windows or config.build_helper or config.window or sys.stdin.isatty()):
        parser.error("Use --list-windows or select --window ID")
    config.helper = build_helper()
    if config.build_helper:
        print(config.helper)
        return 0
    if config.list_windows:
        show_windows(list_windows(config.helper))
        return 0
    if config.window is None:
        config.window = select_window(config.helper)
    asyncio.run(run_ble(config, read_psk(config.psk_file)))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        print("ScreenView stopped.")
        raise SystemExit(130)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f"ScreenView: {error}", file=sys.stderr)
        raise SystemExit(1)
