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

"""Offline ScreenView protocol/lifecycle tests; no devices or real screen capture.

Set SCREENVIEW_TEST_SWIFT=1 to compile and run synthetic helper image tests too.
"""

from collections import deque
import ctypes
from dataclasses import replace
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zlib

import screen_view as view


def unpackbits(data, expected):
    out = bytearray()
    cursor = 0
    while cursor < len(data):
        control = data[cursor]
        cursor += 1
        count = (control & 127) + 1
        if control & 128:
            if cursor >= len(data):
                raise ValueError("Missing repeat")
            out.extend(bytes([data[cursor]]) * count)
            cursor += 1
        else:
            if cursor + count > len(data):
                raise ValueError("Missing literal")
            out.extend(data[cursor:cursor + count])
            cursor += count
        if len(out) > expected:
            raise ValueError("Overflow")
    if len(out) != expected:
        raise ValueError("Wrong length")
    return bytes(out)


def state(**kwargs):
    return replace(view.State(1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0), **kwargs)


def ack(value):
    return view.ACK.pack(*value.__dict__.values())


class Wire:
    def __init__(self, respond):
        self.respond = respond
        self.sent, self.queue = [], deque()
        self.counter = 0

    def _send(self, msg_type, category, op, payload, authed):
        assert authed and msg_type == view.TYPE_CMD and category in (view.CATEGORY, view.SYSTEM_CATEGORY)
        self.counter += 1
        self.sent.append((op, payload, self.counter))
        self.queue.extend(self.respond(op, payload))

    def _read_frame(self, _deadline):
        return self.queue.popleft() if self.queue else None

    @staticmethod
    def _body(frame):
        return frame


def response(op, payload, value=None):
    token = struct.unpack_from("<I", payload)[0]
    return bytes((view.TYPE_RESP, view.CATEGORY, op, 0)) + ack(replace(value or state(), token=token))


class Device:
    """Independent receiver model with length, delta, tile and whole-frame CRC checks."""
    def __init__(self):
        self.state = state()
        self.pixels, self.candidate, self.size = None, None, None
        self.requests = []
        self.hook = None
        self.reject_base_once = False

    def request(self, op, payload=b"", timeout=None):
        self.requests.append((op, payload))
        if op == view.BEGIN:
            frame_id, base, width, height = struct.unpack("<IIHH", payload)
            if base and self.reject_base_once:
                self.reject_base_once = False
                raise view.Rejected(op, view.STATUS_INVALID)
            assert base == 0 or base == self.state.committed
            assert frame_id not in (0, self.state.committed)
            assert (width, height) in view.SIZES.values()
            self.size = width, height
            self.candidate = bytearray(self.pixels if base else bytes(width * height))
            self.state = replace(self.state, assembling=frame_id)
        elif op == view.TILE:
            frame_id, x, y, width, height, codec, reserved = struct.unpack("<IHHHHB3s", payload[:16])
            assert frame_id == self.state.assembling and reserved == bytes(3)
            assert 0 < width <= 32 and 0 < height <= 16
            assert x + width <= self.size[0] and y + height <= self.size[1]
            tile = unpackbits(payload[16:], width * height) if codec == 1 else payload[16:]
            assert len(tile) == width * height and codec in (0, 1)
            for row in range(height):
                offset = (y + row) * self.size[0] + x
                self.candidate[offset:offset + width] = tile[row * width:(row + 1) * width]
        elif op == view.COMMIT:
            frame_id, checksum = struct.unpack("<II", payload)
            assert frame_id == self.state.assembling
            assert checksum == zlib.crc32(self.candidate)
            self.pixels = bytes(self.candidate)
            self.state = replace(self.state, committed=frame_id, assembling=0)
        elif op == view.ABORT:
            assert struct.unpack("<I", payload)[0] == self.state.assembling
            self.candidate = None
            self.state = replace(self.state, assembling=0)
        elif op == view.INFO:
            self.state = replace(self.state, rendered=self.state.committed)
        if self.hook:
            self.hook(op)
        return self.state


class ScreenViewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native_directory = tempfile.TemporaryDirectory()
        folder = Path(cls.native_directory.name)
        source = folder / "bridge.c"
        notice = "\n".join(view.HELPER_SOURCE.read_text().splitlines()[:14]) + "\n"
        source.write_text(notice + r'''
#include "screenview_codec.h"
static screenview_receiver_t receiver;
static uint8_t buffers[2][SCREENVIEW_MAX_PIXELS];
void reset(void) {
    screenview_zero(&receiver, sizeof(receiver));
    receiver.committed = buffers[0]; receiver.candidate = buffers[1];
    receiver.revision = 1;
}
void controls(uint8_t paused, uint8_t zoom) {
    receiver.is_paused = paused; receiver.zoom_index = zoom;
    receiver.revision++; receiver.assembling_id = 0;
}
void rendered(void) { receiver.rendered_id = receiver.committed_id; }
uint8_t receive(uint8_t operation, const uint8_t *input, size_t length, uint8_t *output) {
    return screenview_receive(&receiver, operation, input, length, output);
}
''')
        include = Path(__file__).resolve().parents[1] / "app_sdk/screenview"
        library = folder / "codec.so"
        subprocess.run(["cc", "-std=c11", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror",
                        "-I", str(include), str(source), "-o", str(library)], check=True, timeout=30)
        cls.native = ctypes.CDLL(str(library))
        cls.native.receive.argtypes = [ctypes.c_uint8, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
        cls.native.receive.restype = ctypes.c_uint8
        cls.native.controls.argtypes = [ctypes.c_uint8, ctypes.c_uint8]

    @classmethod
    def tearDownClass(cls):
        cls.native_directory.cleanup()

    def test_packbits_boundary_vectors_and_random(self):
        vectors = [b"", b"a", b"aa", b"aaa", bytes(range(128)), bytes(range(256)),
                   b"x" * 512, bytes(range(127)) + b"yy" + bytes(range(128))]
        generator = random.Random(42)
        vectors += [bytes(generator.randrange(8) for _ in range(size)) for size in range(1, 513)]
        for data in vectors:
            self.assertEqual(unpackbits(view.packbits(data), len(data)), data)
        self.assertEqual(view.packbits(b"a" * 128), b"\xffa")
        self.assertEqual(view.packbits(b"abc"), b"\x02abc")

    def test_raw_when_not_smaller_and_tile_boundaries(self):
        for size in view.SIZES.values():
            pixels = bytes(index % 256 for index in range(size[0] * size[1]))
            tiles = list(view.changed_tiles(pixels, None, size))
            self.assertEqual(len(tiles), (size[0] // 32) * (size[1] // 16))
            self.assertTrue(all(codec == 0 for _, codec, _ in tiles))
            self.assertEqual(list(view.changed_tiles(pixels, pixels, size)), [])
        with self.assertRaises(ValueError):
            list(view.changed_tiles(b"bad", None, (160, 96)))

    def test_exact_category_op_token_and_async_ignored(self):
        def responder(op, payload):
            good = response(op, payload)
            return [bytes((2, 0, op)) + good[3:], bytes((2, view.CATEGORY, op + 1)) + good[3:],
                    bytes((4, 0, 0)) + b"private log", good[:4] + ack(state(token=123)), good]
        protocol = view.Protocol(Wire(responder))
        self.assertEqual(protocol.request(view.INFO).token, 1)

    def test_wrong_ack_never_success(self):
        wire = Wire(lambda op, payload: [response(op, struct.pack("<I", 9))])
        with self.assertRaises(TimeoutError):
            view.Protocol(wire).request(view.INFO)

    def test_busy_retries_new_token_and_authenticated_counter(self):
        calls = []
        def responder(op, payload):
            calls.append(payload)
            return [bytes((2, view.CATEGORY, op, 1))] if len(calls) < 3 else [response(op, payload)]
        wire = Wire(responder)
        with patch.object(view.time, "sleep"):
            self.assertEqual(view.Protocol(wire).request(view.INFO).token, 3)
        self.assertEqual([struct.unpack("<I", data)[0] for data in calls], [1, 2, 3])
        self.assertEqual([counter for _, _, counter in wire.sent], [1, 2, 3])

    def test_busy_is_bounded_and_invalid_ack_is_fatal(self):
        wire = Wire(lambda op, data: [bytes((2, view.CATEGORY, op, 1))])
        with patch.object(view.time, "sleep"), self.assertRaises(view.Rejected):
            view.Protocol(wire).request(view.INFO)
        self.assertEqual(len(wire.sent), view.BUSY_ATTEMPTS)
        invalid = [ack(state(version=2)), ack(state(reserved=1)), ack(state(paused=2)),
                   ack(state(zoom=3)), ack(state(pan_x=1001)), ack(state())[:-1], ack(state()) + b"x"]
        for data in invalid:
            with self.assertRaises(view.ProtocolError):
                view.State.parse(data)

    def test_crc_iso_hdlc(self):
        self.assertEqual(zlib.crc32(b"123456789"), 0xCBF43926)

    def test_full_frame_delta_skip_and_quality(self):
        for size in view.SIZES.values():
            device = Device()
            sender = view.Sender(device, size)
            pixels = bytes(index % 251 for index in range(size[0] * size[1]))
            self.assertTrue(sender.send(pixels, device.state))
            self.assertEqual(device.pixels, pixels)
            self.assertFalse(sender.send(pixels, device.state))
            count = len(device.requests)
            changed = pixels[:-1] + bytes([pixels[-1] ^ 255])
            self.assertTrue(sender.send(changed, device.state))
            delta = device.requests[count:]
            self.assertEqual([op for op, _ in delta], [view.BEGIN, view.TILE, view.COMMIT])
            self.assertEqual(struct.unpack_from("<II", delta[0][1]), (2, 1))
            self.assertEqual(device.pixels, changed)

    def test_base_mismatch_recovers_full_keyframe(self):
        device, size = Device(), (160, 96)
        sender = view.Sender(device, size)
        sender.send(bytes(15360), device.state)
        device.reject_base_once = True
        sender.send(bytes([42]) * 15360, device.state)
        begins = [struct.unpack("<IIHH", payload) for op, payload in device.requests if op == view.BEGIN]
        self.assertEqual([item[1] for item in begins], [0, 1, 0])
        self.assertEqual(device.pixels, bytes([42]) * 15360)

    def test_control_change_discards_candidate_and_forces_keyframe(self):
        device = Device()
        sender = view.Sender(device, (160, 96))
        sender.send(bytes(15360), device.state)
        def change(op):
            if op == view.TILE:
                device.state = replace(device.state, revision=2, zoom=1)
                device.hook = None
        device.hook = change
        with self.assertRaises(view.ControlsChanged):
            sender.send(bytes([17]) * 15360, device.state)
        self.assertEqual(device.pixels, bytes(15360))
        self.assertEqual(device.requests[-1][0], view.ABORT)
        self.assertIsNone(sender.previous)
        sender.send(bytes([29]) * 15360, device.state)
        last_begin = [payload for op, payload in device.requests if op == view.BEGIN][-1]
        self.assertEqual(struct.unpack_from("<II", last_begin)[1], 0)

    def test_commit_ack_must_confirm_id_and_no_candidate(self):
        device = Device()
        def bad_commit(op):
            if op == view.COMMIT:
                device.state = replace(device.state, committed=0, assembling=1)
        device.hook = bad_commit
        sender = view.Sender(device, (160, 96))
        with self.assertRaises(view.ProtocolError):
            sender.send(bytes(15360), device.state)
        self.assertEqual(sender.committed, 0)
        self.assertIsNone(sender.previous)

    def test_begin_ack_must_preserve_previous_committed_id(self):
        device = Device()
        def bad_begin(op):
            if op == view.BEGIN:
                device.state = replace(device.state, committed=99)
        device.hook = bad_begin
        sender = view.Sender(device, (160, 96))
        with self.assertRaises(view.ProtocolError):
            sender.send(bytes(15360), device.state)
        self.assertFalse(any(op == view.TILE for op, _ in device.requests))

    def test_bad_frame_never_begins(self):
        device = Device()
        with self.assertRaises(ValueError):
            view.Sender(device, (160, 96)).send(b"short", device.state)
        self.assertEqual(device.requests, [])

    def test_pause_no_frame_and_uint32_wrap(self):
        device = Device()
        sender = view.Sender(device, (160, 96))
        self.assertFalse(sender.send(bytes(15360), state(paused=1)))
        self.assertEqual(device.requests, [])
        sender.next_id = view.MAX_U32
        sender.send(bytes(15360), device.state)
        sender.send(bytes([1]) * 15360, device.state)
        self.assertEqual(sender.committed, 1)

    def test_session_capture_after_commit_pause_and_cleanup(self):
        events = []
        device = Device()
        device.state = replace(device.state, paused=1)
        info_calls = 0
        original_request = device.request
        def request(op, payload=b"", timeout=None):
            nonlocal info_calls
            events.append(op)
            if op == view.INFO:
                info_calls += 1
                if info_calls > 1:
                    device.state = replace(device.state, paused=0)
            return original_request(op, payload)
        device.request = request
        class FakeCapture:
            def __init__(self, *_args):
                self.count = 0
            def frame(self, size, _state):
                events.append("capture")
                self.count += 1
                return bytes([self.count]) * (size[0] * size[1])
            def close(self):
                events.append("capture_close")
        link = SimpleNamespace(handshake=lambda _key: events.append("auth"),
                               close=lambda: events.append("link_close"))
        config = SimpleNamespace(quality="normal", frames=2, interval=0, helper="unused", window=1)
        with patch.object(view, "Capture", FakeCapture), patch.object(view, "Protocol", return_value=device), \
                patch.object(view, "link_from_stream", return_value=link), patch.object(view, "ensure_app"):
            view.session(config, None, b"private", threading.Event())
        captures = [index for index, event in enumerate(events) if event == "capture"]
        commits = [index for index, event in enumerate(events) if event == view.COMMIT]
        self.assertEqual(len(captures), 2)
        self.assertLess(commits[0], captures[1])
        self.assertGreater(captures[0], events.index(view.INFO))
        self.assertEqual(events[-2:], ["capture_close", "link_close"])

    def test_native_receiver_control_rejection_keeps_same_session(self):
        for operation, pause in ((view.TILE, True), (view.TILE, False), (view.COMMIT, False)):
            with self.subTest(operation=operation, pause=pause):
                self.native.reset()
                events, statuses = [], []
                injected, pause_info = False, 0
                def respond(op, payload):
                    nonlocal injected, pause_info
                    if op == operation and not injected:
                        self.native.controls(int(pause), 0 if pause else 1)
                        injected = True
                    if injected and pause and op == view.INFO:
                        pause_info += 1
                        if pause_info == 3:
                            self.native.controls(0, 0)
                    if op == view.INFO:
                        self.native.rendered()
                    output = ctypes.create_string_buffer(view.ACK.size)
                    status = self.native.receive(op, payload, len(payload), output)
                    statuses.append((op, status))
                    body = bytes((view.TYPE_RESP, view.CATEGORY, op, status))
                    return [body + (output.raw if status == 0 else b"")]
                wire = Wire(respond)
                wire.handshake = lambda _key: events.append("auth")
                wire.close = lambda: events.append("close")
                class FakeCapture:
                    def __init__(self, *_args):
                        pass
                    def frame(self, size, _state):
                        events.append("capture")
                        return bytes([len(events)]) * (size[0] * size[1])
                    def close(self):
                        events.append("capture_close")
                config = SimpleNamespace(quality="normal", frames=1, interval=0, helper="unused", window=1)
                with patch.object(view, "Capture", FakeCapture), patch.object(view, "ensure_app"), \
                        patch.object(view, "link_from_stream", return_value=wire), \
                        patch.object(view.time, "sleep"):
                    view.session(config, None, b"private", threading.Event())
                self.assertEqual(events.count("auth"), 1)
                self.assertEqual(events.count("close"), 1)
                self.assertEqual(events.count("capture"), 2)
                self.assertEqual(events[-2:], ["capture_close", "close"])
                rejected = view.STATUS_BUSY if pause else view.STATUS_INVALID
                self.assertIn((operation, rejected), statuses)
                self.assertEqual(statuses.count((view.COMMIT, 0)), 1)

    def test_busy_without_changed_controls_remains_bounded_failure(self):
        device = Device()
        original = device.request
        def busy(op, payload=b"", timeout=None):
            if op == view.TILE:
                raise view.Rejected(op, view.STATUS_BUSY)
            return original(op, payload)
        device.request = busy
        sender = view.Sender(device, (160, 96))
        with self.assertRaises(view.Rejected):
            sender.send(bytes(15360), device.state)
        self.assertEqual(device.requests[-1][0], view.ABORT)

    def test_builtin_exact_category_operation_and_app_list(self):
        listed = b"\x01" + struct.pack("<BIB", 0, view.APP_CAPABILITIES, len(view.APP_NAME)) + view.APP_NAME.encode()
        def respond(op, _payload):
            data = listed if op == view.APP_LIST else b""
            good = bytes((view.TYPE_RESP, view.SYSTEM_CATEGORY, op, 0)) + data
            return [bytes((2, view.CATEGORY, op, 0)) + data,
                    bytes((2, 0, op + 1, 0)) + data, good]
        wire = Wire(respond)
        protocol = SimpleNamespace(link=wire, request=lambda *args, **kwargs: state())
        view.ensure_app(protocol)
        self.assertEqual([op for op, _, _ in wire.sent], [view.APP_LIST, view.APP_START])
        self.assertEqual(wire.sent[1][1], b"ScreenView")
        for bad in (b"", listed[:-1], listed + b"x", b"\x01" + b"\x00" * 6):
            with self.assertRaises(view.ProtocolError):
                view.parse_apps(bad)

    def test_missing_grant_never_automatically_granted_or_started(self):
        for granted in (0, 1 << 5, 1 << 6):
            listed = b"\x01" + struct.pack("<BIB", 0, granted, len(view.APP_NAME)) + view.APP_NAME.encode()
            wire = Wire(lambda op, _payload: [bytes((2, 0, op, 0)) + listed])
            with self.assertRaisesRegex(RuntimeError, "permission"):
                view.ensure_app(SimpleNamespace(link=wire))
            self.assertEqual([op for op, _, _ in wire.sent], [view.APP_LIST])

    def test_rendered_is_separate_from_committed(self):
        statuses = iter([state(committed=7, rendered=6), state(committed=7, rendered=7)])
        protocol = SimpleNamespace(request=lambda *args, **kwargs: next(statuses))
        stop = SimpleNamespace(is_set=lambda: False, wait=lambda _delay: None)
        self.assertTrue(view.wait_rendered(protocol, 7, stop))
        protocol.request = lambda *args, **kwargs: state(committed=8, rendered=6)
        with self.assertRaises(view.ProtocolError):
            view.wait_rendered(protocol, 7, stop)

    def test_default_psk_file_and_environment_precedence(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "key"
            path.write_text("# local key\n" + "ab" * 32 + "\n")
            with patch.object(view, "DEFAULT_PSK_PATH", path), patch.dict(os.environ, {}, clear=True):
                self.assertEqual(view.read_psk(), bytes.fromhex("ab" * 32))
            with patch.object(view, "DEFAULT_PSK_PATH", path), patch.dict(os.environ, {"HB_PSK": "cd" * 32}):
                self.assertEqual(view.read_psk(), bytes.fromhex("cd" * 32))

    def test_interactive_window_selection_refresh_and_exact_id(self):
        rows = [dict(id=41, app="Fixture", title="Synthetic", width=100, height=50)]
        with patch.object(view, "list_windows", return_value=rows), \
                patch("builtins.input", side_effect=["9", "r", "41"]):
            self.assertEqual(view.select_window("unused"), 41)

    def test_window_permission_error_is_actionable(self):
        result = SimpleNamespace(returncode=1, stdout=b'{"error":"private framework details"}')
        with patch.object(view.subprocess, "run", return_value=result):
            with self.assertRaisesRegex(RuntimeError, "Privacy & Security") as raised:
                view.list_windows("unused")
        self.assertNotIn("private", str(raised.exception))

    def test_bad_psk_does_not_echo_secret(self):
        with patch.dict(os.environ, {"HB_PSK": "sensitive-invalid-value"}):
            with self.assertRaisesRegex(ValueError, "64 hexadecimal") as raised:
                view.read_psk()
        self.assertNotIn("sensitive", str(raised.exception))

    @unittest.skipUnless(os.environ.get("SCREENVIEW_TEST_SWIFT") == "1", "optional Swift synthetic test")
    def test_swift_synthetic_pixels_without_capture(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "screen_capture"
            subprocess.run(["xcrun", "swiftc", "-parse-as-library", str(view.HELPER_SOURCE),
                            "-o", str(binary)], check=True, timeout=120)
            result = subprocess.run([str(binary), "--self-test"], check=True,
                                    capture_output=True, timeout=10)
            self.assertIn(b'"synthetic_only":true', result.stdout)


if __name__ == "__main__":
    unittest.main()
