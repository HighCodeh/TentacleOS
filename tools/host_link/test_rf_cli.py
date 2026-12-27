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

"""RF CLI payload/response tests; no serial port or companion connection."""
import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import types
from unittest.mock import Mock, patch

import rfid_maintenance as rfid

ROOT = Path(__file__).resolve().parents[2]


class FakeLink:
    def __init__(self, status=0, response=b'\x00'):
        self.status, self.response, self.calls = status, response, []

    def cmd(self, category, operation, payload=b''):
        self.calls.append((category, operation, payload))
        return self.status, self.response


def rejects(expected, function, *args, **kwargs):
    try:
        function(*args, **kwargs)
    except expected as error:
        return str(error)
    raise AssertionError(f"{function.__name__} accepted {args}")


def maintenance_ports(cli):
    def port(pid, device="highboy", vid=0xCAFE):
        return types.SimpleNamespace(vid=vid, pid=pid, device=device)

    logs = port(0x4005, "storage")
    unrelated = port(0x4004, "unrelated", 0xFFFF)
    unknown = port(None, "serial", None)
    for pid in (0x4004, 0x4001, 0x4002, 0x4006):
        with patch.object(cli.list_ports, "comports", return_value=[logs, unrelated, unknown, port(pid)]) as poll:
            assert cli.find_port() == "highboy"
            poll.assert_called_once_with()
    for ports in ([], [logs], [unrelated], [unknown], [port(0x4003)],
                  [port(0x4001), port(0x4004, "second")]):
        with patch.object(cli.list_ports, "comports", return_value=ports), \
                patch.object(cli, "read_psk") as key, patch.object(cli, "Link") as opened, \
                patch.object(sys, "argv", ["cli.py", "rfid", "favorites"]):
            assert "--port" in rejects(SystemExit, cli.main)
            key.assert_not_called()
            opened.assert_not_called()
    print("PASS: RFID USB auto-selection excludes MSC logs, unrelated and ambiguous devices")


def maintenance_arguments(cli):
    for words in ([], ["other"], ["folder"], ["folder", "", "browse"], ["prepare", "1"],
                  ["catalog", "x"], ["name", "26"], ["name", "random", "2"], ["name", "-1"],
                  ["timer", "62499", "100"], ["timer", "140001", "500"], ["timer", "140000", "901"],
                  ["timer", "ticks", "570", "26"], ["timer", "ticks", "1280", "231"],
                  ["timer", "ticks", "1281", "26"], ["timer", "ticks", "571", "25"],
                  ["detect", "0"], ["detect", "99"], ["detect", "101"], ["detect", "120100"],
                  ["detect", "100", "200"], ["detect", "100ms"],
                  ["layout"], ["layout", "26"], ["layout", "-1"], ["layout", "1", "2"],
                  ["config"], ["config", "other"], ["config", "em4305", "4"],
                  ["raw_capture"], ["raw_capture", "ask"], ["raw_capture", "ask", "Tag.psk.raw"],
                  ["raw_capture", "ask", "Tag.ask.raw", "99"], ["raw_capture", "psk", "Tag.psk.raw", "120001"],
                  ["raw_emulate"], ["raw_emulate", "Tag.rfid"], ["raw_emulate", "Tag.raw", "99"],
                  ["em4305_read"], ["em4305_read", "16", "DEADBEEF"], ["em4305_read", "4", "nothex"],
                  ["em4305_write"], ["em4305_write", "4", "DEADBEEF", "CAFEBABE"],
                  ["em4305_write", "4", "DEADBEEF", "CAFEBABE", "--confirm", "extra"],
                  ["signal"], ["signal", "auto"], ["signal", "ask", ".txt"],
                  ["signal", "ask", "../a.txt"], ["signal", "ask", "a.TXT"],
                  ["signal", "psk", "é" * 30 + ".txt"], ["signal", "ask", "a.txt", "b"],
                  ["folder", "Sub", "signal", "ask"], ["folder", "Sub", "layout", "0"],
                  ["mkdir", "assets/First"], ["mkdir", "Box/ASSETS"], ["mkdir", "Box//Sub"],
                  ["folder", "Box", "favorites"], ["folder", "Box", "browse", "../other"],
                  ["locate"], ["raw_locate"], ["raw_locate", "un", "expected"],
                  ["raw_locate", "../old"], ["raw_list", "assets"], ["raw_analyze", "Test.rfid"],
                  ["file_info", " Test.raw"], ["file_info", ".hidden.rfid"], ["file_info", "A/B.raw"],
                  ["browse", "bad\x1b"], ["search", ""], ["search", "é" * 32], ["search", "\x9b"],
                  ["search", "\ud800"], ["search", "A", "X.rfid"], ["search", "x", "X.rfid", ""],
                  ["move", "T.raw", "Box"], ["move", "T.raw", "/", "--confirm"],
                  ["folder", "Box", "move", "T.raw", "box", "--confirm"],
                  ["rename", "Old.rfid", "T.raw", "--confirm"], ["delete", "OK.rfid"],
                  ["delete", "T.raw", "--confirm"], ["favorites", "0"], ["favorites", "9"],
                  ["raw_delete", "T.raw"], ["raw_delete", "T.rfid", "--confirm"],
                  ["raw_rename", "T.raw", "T.rfid", "--confirm"],
                  ["raw_rename", "T.raw", "t.RAW", "--confirm"],
                  ["raw_rename", "Café.raw", "CAFÉ.raw", "--confirm"],
                  ["folder", "Café", "move", "T.raw", "CAFÉ", "--confirm"],
                  ["folder", "assets", "raw_delete", "T.raw", "--confirm"],
                  ["favorites", "1", "2"], ["pin", "x"], ["unpin", "a.txt"], ["fav_up"], ["fav_down"]):
        rejects(ValueError, rfid.prepare, words)
    assert set(rfid.HELP).issubset(cli.RFID_CMDS)
    with patch.object(cli, "run_maintenance") as runner, patch.object(cli, "find_port") as port, \
            patch.object(cli, "read_psk") as key, contextlib.redirect_stderr(io.StringIO()):
        for args in (["--ble", "rfid", "delete", "Old.rfid"],
                     ["rfid", "delete", "Old.rfid", "--conf"],
                     ["rfid", "delete", "Old.rfid", "--", "--confirm"],
                     ["rfid", "browse", "--confirm"], ["rfid", "mkdir", "../Box"],
                     ["--device", "X", "rfid", "browse"], ["--ble", "--port", "X", "rfid", "browse"],
                     ["--ble", "rfid", "unknown"], ["--ble", "list"]):
            with patch.object(sys, "argv", ["cli.py", *args]):
                rejects(SystemExit, cli.main)
        runner.assert_not_called()
        port.assert_not_called()
        key.assert_not_called()
        for words in (["folder", "New Box", "move", "Main.raw", "/", "--confirm"],
                      ["signal", "ask"], ["signal", "psk", "Lab A.txt"],
                      ["config", "em4305"], ["layout", "25"],
                      ["raw_capture", "ask", "Sample.ask.raw", "5000"],
                      ["raw_emulate", "Sample.raw", "5000"],
                      ["em4305_read", "4", "DEADBEEF"],
                      ["em4305_write", "4", "12345678", "CAFEBABE", "--confirm"],
                      ["raw_rename", "Sample.raw", "New.RAW", "--confirm"],
                      ["folder", "Lab", "raw_delete", "Old.RAW", "--confirm"],
                      ["rename", "First.rfid", "Second.rfid", "--confirm"],
                      ["delete", "Old.rfid", "--confirm"], ["favorites", "8"]):
            with patch.object(sys, "argv", ["cli.py", "--ble", "rfid", *words]):
                cli.main()
                assert runner.call_args.args[1] == rfid.prepare(words)
    with patch("builtins.input", side_effect=['rfid folder "Box 2" file_info "Test 1.raw"', 'q']), \
            patch.object(rfid, "execute") as request, contextlib.redirect_stdout(io.StringIO()):
        cli.interactive(None)
        request.assert_called_once_with(None, rfid.prepare(["folder", "Box 2", "file_info", "Test 1.raw"]))
    print("PASS: RFID arguments, confirmation, quoted names and rejection before authentication or device access")


def snapshot(op, stage=7, *, error=0, cleanup=0, count=0, more=0, mask=0, pulses=0, extra=b""):
    return struct.pack("<4BIiiI4B", 1, stage, op, int(stage < 7), 7, error, cleanup, pulses,
                       mask, 0, count, more) + extra


def maintenance_results():
    upper, lower = "ÄÅÆÇÉÑÖÜΣΦ.RAW", "äåæçéñöüσφ.raw"
    pin = rfid.prepare(["folder", "CAFÉ", "pin", upper])
    def path(folder, name):
        return b"".join(bytes([len(s.encode())]) + s.encode() for s in (folder, name))
    entry = path("Café", lower)
    result = snapshot(23, count=1, extra=bytes([1, 0, 1]) + entry)
    assert "Café/" + lower in rfid.parse_status(pin, 7, result)[3]
    repeated = snapshot(23, count=2, extra=bytes([0, 0, 2]) + entry + path("CAFÉ", upper))
    rejects(ValueError, rfid.parse_status, rfid.prepare(["favorites"]), 7, repeated)
    listing = rfid.prepare(["browse"])
    packet = snapshot(5, count=2, mask=1, extra=b"\x03Box\x06T.rfid")
    assert "[folder] Box" in rfid.parse_status(listing, 7, packet)[3]
    for offset, value in ((0, 2), (1, 2), (2, 17), (3, 2), (4, 8), (8, 1), (12, 1), (16, 1),
                          (20, 4), (21, 1), (22, 0), (22, 9), (23, 1), (23, 2), (24, 64), (25, 255)):
        rejects(ValueError, rfid.parse_status, listing, 7, packet[:offset] + bytes([value]) + packet[offset+1:])
    for size in range(len(packet)):
        rejects(ValueError, rfid.parse_status, listing, 7, packet[:size])
    rejects(ValueError, rfid.parse_status, listing, 7, packet + b"\0")
    rejects(ValueError, rfid.parse_status, rfid.prepare(["browse", "Box"]), 7, packet)
    for words, op, count, extra in (
            (["locate", "Z.rfid"], 16, 1, b"\0\0\0\x06T.rfid"),
            (["locate", "T.rfid"], 16, 1, b"\x08\0\0\x06T.rfid"),
            (["raw_locate", "T.raw"], 26, 1, b"\x08\0\0\x05T.raw"),
            (["raw_locate", "T.raw"], 26, 1, b"\0\0\0\x06T.rfid"),
            (["raw_locate", "T.raw"], 26, 1, b"\0\0\0\x05Z.raw"),
            (["search", "abc"], 20, 1, b"\0\x06T.rfid"),
            (["search", "T"], 20, 2, b"\0\x06T.rfid" * 2),
            (["favorites"], 23, 2, b"\0\0\2\0\x06T.rfid\0\x06t.RFID"),
            (["favorites", "2"], 23, 0, b"\0\0\0"),
            (["pin", "T.rfid"], 23, 1, b"\1\0\1\0\x06X.rfid"),
            (["fav_up", "T.rfid"], 23, 1, b"\3\0\1\0\x06T.rfid"),
            (["fav_down", "T.rfid"], 23, 1, b"\4\0\1\0\x06T.rfid"),
            (["file_info", "T.rfid"], 19, 0, b"\0\0"),
            (["raw_analyze", "T.raw"], 18, 0, b"\1\0\x1b")):
        rejects(ValueError, rfid.parse_status, rfid.prepare(words), 7, snapshot(op, count=count, extra=extra))
    catalog = b"\x01\x1a" + b"".join(bytes([i, 1, 1, 1, 65+i]) for i in range(26))
    link = Mock()
    link.cmd.side_effect = [(3, b""), (0, catalog)]
    with contextlib.redirect_stdout(io.StringIO()) as output:
        rfid.execute(link, rfid.prepare(["catalog"]))
    assert len(output.getvalue().splitlines()) == 26
    assert [call.args for call in link.cmd.call_args_list] == [(19, 35, b"\x02"), (19, 35, b"")]
    for words, packet in ((["catalog"], catalog), (["catalog"], b"\x02\x1a"),
                          (["timer", "62500", "100"], bytes(24)),
                          (["name", "0"], b"\x01\x01Name.rfid"),
                          (["name", "0"], b"\x01\x00../Name.rfid")):
        rejects(ValueError, rfid.execute, FakeLink(response=packet), rfid.prepare(words))
    print("PASS: RFID ticket binding, incomplete and mismatched pages, filename, timer and catalog replies")


def diagnostic_reports():
    layout = rfid.prepare(["layout", "25"])
    config = rfid.prepare(["config", "em4305"])
    ask = rfid.prepare(["signal", "ask"])
    name = "é" * 29 + "A.txt"
    psk = rfid.prepare(["signal", "psk", name])
    assert layout.payload == struct.pack("<4BII", 1, 11, 25, 0, 0, 0)
    assert config.payload == struct.pack("<4BII", 1, 12, 255, 1, 0, 0)
    assert ask.payload == struct.pack("<4BII", 1, 10, 253, 0, 2000, 0)
    assert psk.payload == struct.pack("<4BI4B", 1, 10, 254, 0, 2000, 0, 63, 0, 0) + name.encode()
    assert psk.changes_storage and psk.timeout_ms == 2000
    assert not any(r.changes_storage for r in (layout, config, ask))
    for request, pulses, report in ((layout, 0, b"Plan  Test\nNo tag accessed"),
                                    (config, 72, b"EM4305  Word 4\nNo writes issued"),
                                    (ask, 0, b"Signal  ASK\nWindow  2000 ms\nPulses  0\nNo pulses observed"),
                                    (psk, 4, b"Signal  PSK\nWindow  2000 ms\nPulses  4\nHigh  2")):
        op = request.operation
        data = struct.pack("<H", len(report)) + report
        packet = snapshot(op, pulses=pulses, extra=data)
        text = rfid.parse_status(request, 7, packet)[3]
        assert text.endswith(report.decode()) and (name in text) == request.changes_storage
        for offset in range(len(packet)):
            rejects(ValueError, rfid.parse_status, request, 7, packet[:offset])
        for invalid in (packet + b"x", snapshot(op, 1, pulses=1, extra=b"\0\0"),
                        snapshot(op, 6, extra=data), snapshot(op, 7, extra=b"\0\0"),
                        snapshot(op, 8, extra=data), snapshot(op, 9, error=0x108, extra=data),
                        snapshot(op, 7, mask=1, extra=data), snapshot(op, 7, extra=b"\1\0\x1b")):
            rejects(ValueError, rfid.parse_status, request, 7, invalid)
        if op == 11:
            for stage in (2, 7):
                rejects(ValueError, rfid.parse_status, request, 7,
                        snapshot(op, stage, pulses=1, extra=data if stage == 7 else b"\0\0"))
        else:
            status = snapshot(op, 2, pulses=73, extra=b"\0\0")
            assert "73 pulses" in rfid.parse_status(request, 7, status)[3]
    capture = rfid.prepare(["raw_capture", "ask", "Tag.ask.raw", "5000"])
    replay = rfid.prepare(["raw_emulate", "Tag.ask.raw", "5000"])
    assert capture.payload[:12] == struct.pack("<4BI4B", 3, rfid.RAW_CAPTURE, 253, 0, 5000, 0, 11, 0, 1)
    assert replay.payload[:12] == struct.pack("<4BI4B", 3, rfid.RAW_EMULATE, 255, 0, 5000, 0, 11, 0, 1)
    assert capture.changes_storage and not replay.changes_storage
    for request, report in ((rfid.prepare(["em4305_read", "4", "DEADBEEF"]),
                             b"EM4305  Word 4\nData 12345678\nAuthenticated  Yes"),
                            (rfid.prepare(["em4305_write", "5", "12345678", "CAFEBABE", "--confirm"]),
                             b"EM4305  Word 5\nWrite 12345678\nAuthenticated  Yes")):
        assert request.payload[:12] == struct.pack("<4BI4B", 1, request.operation, 255, 1, 30000,
                                                    len(request.payload) - 12, 0, 0, 0)
        memory_packet = snapshot(request.operation, pulses=12,
                                 extra=struct.pack("<H", len(report)) + report)
        assert rfid.parse_status(request, 7, memory_packet)[3].endswith(report.decode())
    rejects(ValueError, rfid.parse_status, ask, 7, packet)
    rejects(ValueError, rfid.parse_status, psk, 7, packet[:16] + b"\7" + packet[17:])
    for request, error, expected in ((config, 0x107, "unknown"), (layout, 0x106, "unsupported"),
                                     (psk, 0x103, "microSD"), (ask, 0x103, "frontend")):
        link = Mock()
        link.cmd.side_effect = [(0, struct.pack("<I", 7)), (0, snapshot(
            request.operation, 9, error=error, extra=b"\0\0"))]
        with contextlib.redirect_stderr(io.StringIO()):
            try:
                rfid.execute(link, request)
            except RuntimeError as exc:
                assert expected in str(exc), exc
            else:
                raise AssertionError("Failure reported as success")
        assert link.cmd.call_count == 2
    print("PASS: layout, public settings, aggregate signal, progress and report binding")


def passive_field():
    default, maximum = rfid.prepare(["detect"]), rfid.prepare(["detect", "120000"])
    assert default.payload == struct.pack("<4BII", 1, 13, 255, 0, 5000, 0)
    assert maximum.timeout_ms == 120000 and not maximum.changes_storage

    def sample(hz, windows, in_band):
        payload = struct.pack("<IIIHHBBHH", 0, hz, 3 if windows else 0, 0, windows, in_band, 0, 0, 0)
        return snapshot(13, 2, extra=payload)

    empty = sample(0, 0, False)
    assert rfid.parse_status(default, 7, empty)[3] == ""
    for hz, present in ((79999, 0), (80000, 1), (200000, 1), (200001, 0)):
        valid = sample(hz, 50, present)
        text = rfid.parse_status(default, 7, valid)[3]
        assert f"{hz} Hz" in text and ("present" if present else "absent") in text
        rejects(ValueError, rfid.parse_status, default, 7, sample(hz, 50, not present))
        for offset in (24, 36, 41, 42):
            rejects(ValueError, rfid.parse_status, default, 7, valid[:offset]+b"\x01"+valid[offset+1:])
    for packet in (empty[:-1], empty+b"x", sample(10, 0, False), sample(80000, 51, True),
                   snapshot(13, 1, extra=valid[24:]), snapshot(13, 7, extra=empty[24:]),
                   snapshot(13, 2, extra=empty[24:-2]+b"\x01\0x")):
        rejects(ValueError, rfid.parse_status, default, 7, packet)
    progress, final = io.StringIO(), io.StringIO()
    link = Mock()
    current = sample(125000, 1, True)
    report = b"External field\nPassive only"
    complete = snapshot(13, extra=current[24:-2] + struct.pack("<H", len(report)) + report)
    link.cmd.side_effect = [(0, struct.pack("<I", 7)), (0, empty), (0, current), (0, current), (0, complete)]
    with contextlib.redirect_stdout(final), contextlib.redirect_stderr(progress), patch.object(rfid.time, "sleep"):
        rfid.execute(link, default)
    assert final.getvalue().strip() == report.decode() and progress.getvalue().count("Window 1/50") == 1
    assert all(call.args[1] == 0x21 for call in link.cmd.call_args_list[1:])
    print("PASS: passive field duration, edge samples, band boundaries, progress, reserved bytes and final report")


def maintenance_lifecycle(cli):
    request = rfid.prepare(["mkdir", "Bench"])
    ticket = struct.pack("<I", 7)
    admitted = 0, ticket
    starting = 0, snapshot(21, 1)
    stopping = 0, snapshot(21, 6, cleanup=0x103)
    cancelled = 0, snapshot(21, 8)
    done = 0, snapshot(21)
    pending, released = (0, b"\1"), (0, b"\0")

    def attempt(sequence, expected, *, exception=None, cancel=(False,), timeout=60, release=8):
        link, out, err = Mock(), io.StringIO(), io.StringIO()
        link.cmd.side_effect = sequence
        interrupts = iter(cancel)
        with patch.object(rfid.time, "sleep"), patch.object(rfid, "JOB_TIMEOUT", timeout), \
                patch.object(rfid, "RELEASE_TIMEOUT", release), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            def run():
                rfid.execute(link, request, cancelled=lambda: next(interrupts, False))
            if exception:
                message = rejects(exception, run)
                assert not out.getvalue()
            else:
                run()
                message = out.getvalue()
        calls = [call.args for call in link.cmd.call_args_list]
        assert [call[1] for call in calls] == expected, calls
        for category, opcode, payload in calls:
            assert category == 0x13
            if opcode == 0x20:
                assert payload == request.payload
            else:
                assert payload == (ticket if sequence[0] == admitted else b"")
        assert expected.count(0x20) <= 1
        return message, err.getvalue()

    start, poll, stop = 0x20, 0x21, 0x22
    result, logs = attempt([admitted, starting, starting, stopping, done], [start] + [poll] * 4)
    assert result.strip() == "Created Bench" and logs.count("Starting") == 1 and "cleanup 0x103" in logs
    for status in (1, 3, 4):
        message, logs = attempt([(status, b"")], [start], exception=RuntimeError)
        assert "refused" in message and not logs
    for unknown in ((0, bytes(4)), (2, b""), (0, ticket[:2]), TimeoutError("no RESP")):
        message, logs = attempt([unknown, released], [start, stop], exception=OSError)
        assert "unconfirmed" in logs and "Inspect the library" in logs and "admitted" not in logs
    message, logs = attempt([admitted, (0, b""), OSError("lost")], [start, poll, stop], exception=OSError)
    assert "release unconfirmed" in logs and "Inspect the library" in logs
    message, logs = attempt([admitted, PermissionError("invalid session")], [start, poll],
                            exception=PermissionError)
    assert "Disconnect" in logs and "Inspect the library" in logs
    message, logs = attempt([admitted, (0, snapshot(21, 9, error=0x10d))], [start, poll],
                            exception=RuntimeError)
    assert "already exists" in message and "unconfirmed" not in logs
    original = request
    for words in (["move", "X.raw", "Lab"], ["rename", "X.rfid", "Y.rfid"], ["delete", "X.rfid"],
                  ["raw_rename", "X.raw", "Y.raw"], ["raw_delete", "X.raw"]):
        request = rfid.prepare([*words, "--confirm"])
        error = snapshot(request.operation, 9, error=0x108)
        message, logs = attempt([admitted, (0, error)], [start, poll], exception=RuntimeError)
        assert "favorites index" in message and "unconfirmed" not in logs
    request = rfid.prepare(["pin", "A.rfid"])
    message, logs = attempt([admitted, (0, snapshot(23, 9, error=0x104))], [start, poll],
                            exception=RuntimeError)
    assert "full (32)" in message and "limit (4096)" in message and "unconfirmed" not in logs
    request = original
    message, logs = attempt([], [], exception=InterruptedError, cancel=(True,))
    assert "before admission" in message and not logs
    message, logs = attempt([admitted, pending, pending, released, cancelled], [start, stop, stop, stop, poll],
                            exception=InterruptedError, cancel=(False, True))
    assert "resources released" in message and logs.count("resources still held") == 1
    message, logs = attempt([admitted, released, done], [start, stop, poll], cancel=(False, True))
    assert "Created Bench" in message and "unconfirmed" not in logs
    message, logs = attempt([admitted, released, cancelled], [start, stop, poll], exception=TimeoutError, timeout=0)
    assert "timed out" in message and "unconfirmed" not in logs
    for failure in ((0, b"\x02"), (2, b""), TimeoutError()):
        message, logs = attempt([admitted, failure], [start, stop], exception=OSError, timeout=0)
        assert "unconfirmed" in logs and "Inspect the library" in logs
    message, logs = attempt([admitted, released, starting], [start, stop, poll], exception=OSError, timeout=0)
    assert "still active" in message and "unconfirmed" in logs
    message, logs = attempt([admitted], [start], exception=TimeoutError, timeout=0, release=0)
    assert "release timed out" in message and "unconfirmed" in logs

    stream = Mock()
    link = cli.Link(None, stream=stream)
    rejects(PermissionError, link.cmd, 19, start, request.payload)
    stream.write.assert_not_called()
    link.k_a2d = link.k_d2a = bytes(32)
    stream.write.side_effect = len
    # Frame authentication and fragmentation are exercised against the P4 in test_pairing.
    with patch.object(link, "_read_frame", side_effect=[b"x", b"y", b"z"]), \
            patch.object(link, "_body", side_effect=[b"\2\x12\x20\0", b"\2\x13\x21\0",
                                                     b"\2\x13\x20\0" + ticket]):
        assert link.cmd(19, start, request.payload) == admitted
    with patch.object(link, "_read_frame", return_value=b"x"), \
            patch.object(link, "_body", return_value=b"\x02\x13\x21"):
        rejects(ValueError, link.cmd, 19, poll, ticket)
    with patch.object(link, "_read_frame", return_value=None):
        rejects(TimeoutError, link.cmd, 19, poll, ticket)
    stream.write.side_effect = None
    stream.write.return_value = 1
    rejects(OSError, link.cmd, 19, poll, ticket)
    assert link.k_a2d is None and link.k_d2a is None
    rejects(PermissionError, link.cmd, 19, poll, ticket)
    link.close()
    stream.close.assert_called_once()
    print("PASS: authenticated command matching, stop, timeout, cleanup, late completion and no mutation replay")


def main():
    serial = types.ModuleType('serial')
    tools = types.ModuleType('serial.tools')
    tools.list_ports = types.SimpleNamespace(comports=lambda: [])
    with patch.dict(sys.modules, {'serial': serial, 'serial.tools': tools}):
        spec = importlib.util.spec_from_file_location('host_link_rf_cli_test', ROOT / 'tools/host_link/cli.py')
        cli = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cli)
    maintenance_ports(cli)
    frame = struct.pack("<IBIBBIIB", 7, 2, 433920000, 56, 0, 0, 0, 11) + b"FramingOnly"
    assert cli.dec_subghz_rx(9, 2, frame) == "SUBGHZ [7] FramingOnly 433920000Hz format only (RX) bits=56"
    assert cli.dec_subghz_rx(9, 2, frame[:-1]) is None
    assert "decoded=1" in cli.dec_subghz_rx(9, 2, frame[:4] + b"\x01" + frame[5:])
    maintenance_arguments(cli)
    maintenance_results()
    diagnostic_reports()
    passive_field()
    maintenance_lifecycle(cli)
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        link = FakeLink()
        cli.nfc_read(link, [])
        assert link.calls == [(0x12, 1, b'\x00')]
        for tech, code in cli.NFC_TECHNOLOGIES.items():
            data = bytearray(17)
            data[0], data[1], data[2], data[3] = 1, code, 1, 4
            data[4:8] = b'ABCD'
            link = FakeLink(response=bytes(data))
            cli.nfc_read(link, [tech])
            assert link.calls == [(0x12, 1, bytes([code]))]
        link = FakeLink(response=b'\x01ABCDE\x01\x34\x12')
        cli.rfid_read(link, [])
        assert link.calls == [(0x13, 1, struct.pack('<H', 500))]
        for category in (0x12, 0x13):
            link = FakeLink(response=b'\x01\x02')
            cli.rf_status(link, category)
            assert link.calls == [(category, 3, b'')]
        for func, arguments in ((cli.nfc_read, ['x']), (cli.nfc_read, ['a', 'b']),
                                (cli.rfid_read, ['39']), (cli.rfid_read, ['501'])):
            link = FakeLink()
            try:
                func(link, arguments)
            except ValueError:
                pass
            else:
                raise AssertionError('invalid argument accepted')
            assert not link.calls
        for function in (cli.nfc_read, cli.rfid_read):
            for data in (b'', b'\x01', b'\x00\x00'):
                try:
                    function(FakeLink(response=data), [])
                except ValueError:
                    pass
                else:
                    raise AssertionError('malformed response accepted')
            function(FakeLink(status=1, response=b''), [])
    with contextlib.redirect_stdout(output):
        key='FFFFFFFFFFFF';data='CA'*16
        link=FakeLink(response=bytes.fromhex(data));cli.nfc_block(link,['4',key])
        assert link.calls==[(0x12,4,b'\x04'+bytes.fromhex(key))]
        link=FakeLink(response=b'');cli.nfc_block(link,['4',key,data],True)
        assert link.calls==[(0x12,5,b'\x04'+bytes.fromhex(key+data))]
        for args,is_write in [(['64',key],False),(['4','FF'],False),(['3',key,data],True),(['0',key,data],True),(['4',key,'CA'],True)]:
            link=FakeLink()
            try: cli.nfc_block(link,args,is_write)
            except ValueError: pass
            else: raise AssertionError('invalid block request accepted')
            assert not link.calls
        try: cli.nfc_block(FakeLink(response=b''),['4',key])
        except ValueError: pass
        else: raise AssertionError('short block accepted')
    assert 'no card found' in output.getvalue()
    assert 'samples=4660' in output.getvalue()
    print('PASS: NFC/RFID CLI encodes bounded requests and rejects malformed results without device access')


if __name__ == '__main__':
    main()
