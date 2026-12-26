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

"""Exercise the worker, browser, UART, Host Link and P4 storage together offline."""
import contextlib
import io
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/fatfs"))
from prepare import prepare
from test_fatfs import ram_disk_headers, ram_disk_source
sys.path.insert(0, str(ROOT / "tools/power_policy"))
from test_lf_counter import fixture as counter_fixture
sys.path.insert(0, str(ROOT / "tools/console"))
from patch_linenoise import patched_source
sys.path.insert(0, str(ROOT / "tools/host_link"))
import rfid_maintenance
import test_pairing

IDF = Path(os.environ.get("HIGHBOY_P4_IDF_PATH") or os.environ.get("IDF_PATH")
           or Path.home() / "esp/v6.1/esp-idf")
SERVICE = ROOT / "firmware_p4/components/Service/rfid"
NOTICE = (SERVICE / "rfid_service.c").read_text().split("#include", 1)[0]
P4_LINK = SERVICE.parent / "host_link"
C5_LINK = ROOT / "firmware_c5/components/Service/host_link"


def pairing_objects(tmp, compiler):
    security = tmp / "pairing"
    test_pairing.fixtures(security)
    cflags, ldflags = test_pairing.crypto_flags()
    flags = [compiler, "-std=c11", "-D_XOPEN_SOURCE=700", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread",
             "-I", str(security), "-I", str(P4_LINK / "include"), *cflags]
    # Pairing has its own clock and LED fakes. Keep its test SDK local to these two units.
    flags += ["-D" + name + "=pairing_" + name for name in
              ("esp_err_to_name", "esp_timer_get_time", "led_signal_info", "led_signal_error")]
    objects = []
    for source in (P4_LINK / "host_link_sec.c", ROOT / "tools/host_link/tests/pairing_crypto_shim.c"):
        target = str(security / (source.stem + ".o"))
        subprocess.run([*flags, "-c", str(source), "-o", target], check=True, timeout=60)
        objects.append(target)
    return [*objects, *ldflags]


class SignedPort:
    def __init__(self, process, *, drop_start=False):
        self.process = process
        self.drop_start = drop_start
        self.queue = bytearray()
        self.closed = False
        self.frames = []

    def close(self):
        self.closed = True

    def read(self, count):
        n = min(13, count)
        part = bytes(self.queue[:n])
        del self.queue[:n]
        return part

    def write(self, frame):
        assert not self.closed and not self.queue
        worker = self.process
        worker.stdin.write(struct.pack("<H", len(frame)) + frame)
        worker.stdin.flush()
        deadline = time.monotonic() + 5

        def receive(length):
            data = bytearray()
            while len(data) < length:
                remaining = deadline - time.monotonic()
                assert remaining > 0 and select.select([worker.stdout], [], [], remaining)[0], \
                    "Timed out waiting for signed P4 session"
                chunk = os.read(worker.stdout.fileno(), length - len(data))
                assert chunk, "Truncated reply from signed P4 session"
                data.extend(chunk)
            return data

        size, = struct.unpack("<H", receive(2))
        assert 13 <= size <= 4096
        self.queue.extend(receive(size))
        assert len(self.queue) == size
        self.frames.append((frame[10], frame[12], len(frame), size))
        if self.drop_start and frame[10:13] == b"\x01\x13\x20":
            self.queue.clear()
            raise ConnectionError("Disconnected after START")
        return len(frame)


def check_signed_sessions(tmp, runner):
    cli = test_pairing.load_client("cli")
    folder = "A" * 63
    old_name = "X" * 59 + ".RAW"
    new_name = "Y" * 59 + ".raw"
    contents = b"fixture for filename operations only"
    for ble in (False, True):
        cwd = tmp / ("signed-ble" if ble else "signed-usb")
        root = cwd / "rfid" / folder
        root.mkdir(parents=True)
        for i in range(16):
            (root / (f"{i:02d}" + "x" * 56 + ".rfid")).write_bytes(contents)
        (root / old_name).write_bytes(contents)

        def run(*words):
            with runner("--" + cwd.name, cwd=cwd) as process:
                port = SignedPort(process)
                reply, progress = test_pairing.maintenance_run(
                    cli, port, words, is_ble=ble, auto_usb=not ble)
                assert [frame[0] for frame in port.frames] == [0x10, 0x12, 1, 1]
                assert [frame[1] for frame in port.frames] == [0, 0, 0x20, 0x21]
                assert "admitted, ticket" in progress
                return reply, port.frames[2][2], port.frames[3][3]

        plan, _, _ = run("layout", "11")
        assert "Plan  FDX-B\nNo tag accessed" in plan and "EM4305  Plan" in plan, plan
        settings, _, _ = run("config", "em4305")
        assert "EM4305  Word 4\nReply parity  OK" in settings and "No writes issued" in settings
        signal, _, _ = run("signal", "ask")
        assert "Signal  ASK\nWindow  2000 ms\nPulses  4" in signal and "High time  49.9%" in signal
        report = root.parent / ("é" * 29 + "A.txt")
        signal, _, _ = run("signal", "psk", report.name)
        actual = report.read_text()
        assert "Saved /sdcard/rfid/" + report.name + "\n" + actual in signal
        assert actual.startswith("Signal  PSK\n") and "Width distribution" in actual
        with runner("--" + cwd.name, cwd=cwd) as process:
            port = SignedPort(process)
            reply, _ = test_pairing.maintenance_run(
                cli, port, ["signal", "ask", report.name], is_ble=ble,
                expected_error="report name already in use on microSD")
            assert "Saved" not in reply and report.read_text() == actual
            assert [row[1] for row in port.frames].count(0x20) == 1
        report.unlink()

        # Hold a real analysis with synthetic samples, before it can touch the destination.
        for disconnect in (False, True):
            with runner("--" + cwd.name, "--hold-signal", cwd=cwd) as process:
                port = SignedPort(process)
                link = cli.Link(None, stream=port)
                request = rfid_maintenance.prepare(["signal", "ask", report.name])
                try:
                    link.handshake(bytes(range(1, 33)))
                    if disconnect:
                        status, ticket = link.cmd(0x13, 0x20, request.payload)
                        assert status == 0 and len(ticket) == 4
                        assert link.cmd(0x13, 0x20, request.payload) == (1, b"")
                        link.handshake(bytes(range(1, 33)))
                        assert link.cmd(0x13, 0x21, ticket) == (4, b"")
                    else:
                        reply, progress = io.StringIO(), io.StringIO()
                        with contextlib.redirect_stdout(reply), contextlib.redirect_stderr(progress):
                            try:
                                rfid_maintenance.execute(link, request,
                                                         cancelled=lambda: len(port.frames) >= 4)
                            except InterruptedError as error:
                                assert "resources released" in str(error)
                            else:
                                raise AssertionError("Signal cancellation was not confirmed")
                        assert "ASK  4 pulses" in progress.getvalue() and not reply.getvalue()
                        assert [row[1] for row in port.frames] == [0, 0, 0x20, 0x21, 0x22, 0x22, 0x21]
                    plan_request = rfid_maintenance.prepare(["layout", "0"])
                    status, fresh = link.cmd(0x13, 0x20, plan_request.payload)
                    assert status == 0 and link.cmd(0x13, 0x21, fresh)[1][1] == 7
                finally:
                    link.close()
            assert not report.exists()

        prefix = ("folder", folder)
        selected = "08" + "x" * 56 + ".rfid"
        reply, _, size = run(*prefix, "locate", selected)
        assert selected in reply and "Page 2  Row 1" in reply and size == 632
        reply, _, size = run(*prefix, "browse")
        assert "Next  rfid" in reply and size == 30 + 24 + 8 * 64
        for i in range(16):
            (root / (f"{i:02d}" + "x" * 57 + ".raw")).write_bytes(contents)
        chosen_raw = "08" + "x" * 57 + ".raw"
        reply, _, size = run(*prefix, "raw_locate", chosen_raw)
        assert "> " + folder + "/" + chosen_raw in reply and "Page 2  Row 1" in reply
        assert "Next  rfid folder " + folder + " raw_list " in reply and size == 632
        assert "Pairs" not in reply and selected not in reply
        reply, _, _ = run(*prefix, "pin", old_name)
        assert folder + "/" + old_name in reply
        reply, size, _ = run(*prefix, "raw_rename", old_name, new_name, "--confirm")
        assert "Renamed to " + folder + "/" + new_name in reply and size == 29 + 201
        assert not (root / old_name).exists() and (root / new_name).read_bytes() == contents
        reply, _, _ = run("favorites")
        assert folder + "/" + new_name in reply and old_name not in reply
        reply, _, _ = run(*prefix, "raw_delete", new_name, "--confirm")
        assert new_name in reply and not (root / new_name).exists()
        assert "No favorites." in run("favorites")[0]
        assert (root / selected).read_bytes() == contents

        archive = root / ("H" * 58 + ".RFID")
        envelope = (b"Filetype: Flipper RFID key\r\nVersion: 1\r\n"
                    b"# Archive check\r\nKey type: I40134\r\nData: ")
        for field, expected in ((b"00 00 00", "Indala26\nLegacy I40134 converted"),
                                (b"00 00", "Legacy I40134\nInvalid length"),
                                (b"00 " * 33, "Legacy I40134\nInvalid length"),
                                (b"00 " * 33 + b"ZZ", "Malformed"),
                                (b"00 00 ZZ", "Malformed")):
            original = envelope + field + b"\r\n"
            archive.write_bytes(original)
            modified = archive.stat().st_mtime_ns
            report, _, _ = run(*prefix, "file_info", archive.name)
            summary = (f"{folder}/{archive.name}\nRFID  {expected}\n"
                       f"Size  {len(original)} bytes\nModified\n")
            assert report.count(summary) == 1 and report.split(summary)[1].strip(), report
            if b"ZZ" in field:
                assert "Issue  Invalid hex\nLine  5" in report and "ZZ" not in report
            elif len(field.split()) == 3:
                assert "Version  1\nStored  4 bytes" in report
            else:
                assert ("Issue  Wrong length\nLine  5\n"
                        f"Stored  {len(field.split())} bytes\nExpected  3 bytes") in report
            assert "Data:" not in report and "00 00" not in report and "Archive check" not in report
            assert archive.read_bytes() == original and archive.stat().st_mtime_ns == modified
        archive.unlink()

        # The synchronous filesystem call can finish before a lost acknowledgement.
        with runner("--" + cwd.name, cwd=cwd) as process:
            port = SignedPort(process, drop_start=True)
            reply, progress = test_pairing.maintenance_run(
                cli, port, [*prefix, "rename", selected, "Moved.rfid", "--confirm"],
                is_ble=ble, expected_error="Disconnected after START")
            assert [frame[1] for frame in port.frames] == [0, 0, 0x20]
            assert "Renamed" not in reply and "admitted" not in progress
            assert "unconfirmed" in progress and "Inspect the library" in progress
        assert not (root / selected).exists() and (root / "Moved.rfid").read_bytes() == contents
        assert "Moved.rfid" in run(*prefix, "file_info", "Moved.rfid")[0]

        # The signed fixture pauses Pin inside the storage lease before the index write.
        library = root.parent
        index = library / ".favorites"
        before = index.read_bytes()
        pin = rfid_maintenance.prepare([*prefix, "pin", "Moved.rfid"])
        for disconnect in (False, True):
            with runner("--" + cwd.name, "--hold-pin", cwd=cwd) as process:
                port = SignedPort(process)
                link = cli.Link(None, stream=port)
                try:
                    link.handshake(bytes(range(1, 33)))
                    status, ticket = link.cmd(0x13, 0x20, pin.payload)
                    assert status == 0 and len(ticket) == 4
                    status, data = link.cmd(0x13, 0x21, ticket)
                    assert status == 0 and len(data) == 24 and data[1:4] == bytes((1, 23, 1))
                    assert data[4:8] == ticket and not any(data[8:])
                    assert link.cmd(0x13, 0x20, pin.payload) == (1, b"")
                    if not disconnect:
                        assert link.cmd(0x13, 0x22, ticket) == (0, b"\1")
                        assert link.cmd(0x13, 0x22, ticket) == (0, b"\0")
                        status, data = link.cmd(0x13, 0x21, ticket)
                        assert status == 0 and len(data) == 24 and data[1:4] == bytes((8, 23, 0))
                        assert data[4:8] == ticket and not any(data[8:])
                        query = rfid_maintenance.prepare(["favorites"])
                        status, new_ticket = link.cmd(0x13, 0x20, query.payload)
                        assert status == 0 and new_ticket != ticket
                        status, data = link.cmd(0x13, 0x21, new_ticket)
                        assert status == 0 and data[1] == 7 and not any(data[22:])
                finally:
                    link.close()
            assert index.read_bytes() == before and not list(library.glob(".favorites.*"))
            assert (root / "Moved.rfid").read_bytes() == contents
        assert "Moved.rfid" in run(*prefix, "pin", "Moved.rfid")[0]
        assert "No favorites." in run(*prefix, "unpin", "Moved.rfid")[0]

        passive = rfid_maintenance.prepare(["detect", "5000"])
        # The first STOP reports a still-running passive counter. Recheck before reuse.
        with runner("--" + cwd.name, cwd=cwd) as process:
            port = SignedPort(process)
            link = cli.Link(None, stream=port)
            try:
                link.handshake(bytes(range(1, 33)))
                reply, progress = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(reply), contextlib.redirect_stderr(progress):
                    try:
                        rfid_maintenance.execute(
                            link, passive, cancelled=lambda: len(port.frames) >= 4)
                    except InterruptedError as error:
                        assert "resources released" in str(error)
                    else:
                        raise AssertionError("Passive measurement was not cancelled")
                assert "Window 1/50" in progress.getvalue()
                assert "resources still held" in progress.getvalue() and not reply.getvalue()
                assert [row[1] for row in port.frames] == [0, 0, 0x20, 0x21, 0x22, 0x22, 0x21]
                with contextlib.redirect_stdout(reply), contextlib.redirect_stderr(progress):
                    rfid_maintenance.execute(link, rfid_maintenance.prepare(["detect", "200"]))
                assert "Samples  2" in reply.getvalue() and "Passive only" in reply.getvalue()
            finally:
                link.close()

        # A transport can disappear with a live counter, without any STOP on the wire.
        with runner("--" + cwd.name, cwd=cwd) as process:
            link = cli.Link(None, stream=SignedPort(process))
            try:
                previous = None
                for _ in range(2):
                    link.handshake(bytes(range(1, 33)))
                    if previous:
                        assert link.cmd(0x13, 0x21, previous) == (4, b"")
                        assert link.cmd(0x13, 0x22, previous) == (4, b"")
                    status, ticket = link.cmd(0x13, 0x20, passive.payload)
                    assert status == 0 and len(ticket) == 4 and ticket != previous
                    status, data = link.cmd(0x13, 0x21, ticket)
                    assert status == 0 and data[4:8] == ticket and data[1] == 2
                    other = rfid_maintenance.prepare(["browse"])
                    assert link.cmd(0x13, 0x20, other.payload) == (1, b"")
                    previous = ticket
            finally:
                link.close()

        # A new pairing on the same P4 retires the preceding ticket, even for a completed job.
        with runner("--" + cwd.name, cwd=cwd) as process:
            previous = None
            for _ in range(2):
                link = cli.Link(None, stream=SignedPort(process))
                try:
                    assert link.handshake(bytes(range(1, 33))) == "41:42:43:44:45:46"
                    if previous:
                        assert link.cmd(0x13, 0x21, previous) == (4, b"")
                        assert link.cmd(0x13, 0x22, previous) == (4, b"")
                    request = rfid_maintenance.prepare(["favorites"])
                    status, ticket = link.cmd(0x13, request.opcode, request.payload)
                    assert status == 0 and len(ticket) == 4 and ticket != previous
                    status, data = link.cmd(0x13, 0x21, ticket)
                    assert status == 0 and data[4:8] == ticket and data[1] == 7
                    previous = ticket
                finally:
                    link.close()
                assert not link.k_a2d and not link.k_d2a and link.ser.closed
    print("PASS: authenticated archive metadata, invalid lengths and malformed fields over USB and BLE")
    print("PASS: signed public config, plans, signal reports, collisions, interruption and reentry over USB and BLE")
    print("PASS: signed Pin cancellation before commit, pending STOP, disconnect and reentry over USB and BLE fixtures")
    print("PASS: production pairing, Host Link frames and RFID worker over simulated USB and BLE")


def check_maintenance(tmp):
    work = tmp / "maintenance"
    work.mkdir()
    root = work / "rfid"
    @contextlib.contextmanager
    def runner(*flags, cwd=work):
        process = subprocess.Popen([str(tmp / "interop"), *flags], cwd=cwd, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE)
        try:
            yield process
        finally:
            process.stdin.close()
            try:
                status = process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
            finally:
                process.stdout.close()
        assert status == 0

    class Worker:
        def cmd(self, category, opcode, payload):
            assert category == 0x13
            worker.stdin.write(struct.pack("<BBH", category, opcode, len(payload)) + payload)
            worker.stdin.flush()
            assert select.select([worker.stdout], [], [], 5)[0], "P4 worker did not reply"
            packet = bytes.fromhex(worker.stdout.readline(2200).decode())
            assert packet, (opcode, payload)
            return packet[0], packet[1:]

    def run(*words, failure=None):
        request = rfid_maintenance.prepare(words)
        reply, progress = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(reply), contextlib.redirect_stderr(progress):
            try:
                rfid_maintenance.execute(Worker(), request)
            except RuntimeError as error:
                assert failure and failure in str(error), (words, error)
                assert not reply.getvalue()
            else:
                assert failure is None, words
        if request.opcode == 0x20:
            assert "admitted, ticket" in progress.getvalue(), words
        return reply.getvalue().strip()

    check_signed_sessions(tmp, runner)
    with runner("--diagnostics") as worker:
        assert "Reply parity  OK" in run("config", "em4305")
        run("config", "em4305", failure="invalid public reply")
        run("config", "em4305", failure="timed out")
        for mode in ("ask", "psk"):
            assert "Signal  " + mode.upper() + "\nWindow  2000 ms" in run("signal", mode)
        passive = run("detect", "200")
        assert "Samples  2" in passive and "Field  Present" in passive and "Passive only" in passive
        assert "Field  Absent" in run("detect", "100")
        assert not root.exists()
    with runner("--outputs") as worker:
        run("detect", "100", failure="check GPIO2 and GPIO11")
    with runner() as worker:
        catalog = run("catalog")
        assert len(catalog.splitlines()) == 26 and "EM4100" in catalog and "FDX-B" in catalog
        for index, line in enumerate(catalog.splitlines()):
            name = line.strip().split("  ")[1]
            assert run("layout", str(index)).startswith("Plan  " + name + "\nNo tag accessed")
        for style in ("token", "date", "date-first", "words", "words-first"):
            assert run("name", style, "25").endswith(".rfid")
        assert run("name", "0").endswith(".rfid")
        assert "123456.7901 Hz  45.7031%" in run("timer", "123400", "456")
        assert "140105.0788 Hz  89.8438%" in run("timer", "ticks", "571", "230")
        assert "62500.0000 Hz  10.1562%" in run("timer", "ticks", "1280", "26")
        assert not root.exists()
        assert run("prepare") == "Library ready." and root.is_dir()
        assert run("browse") == "No files."
        assert run("favorites") == "No favorites."
        archive = root / "Old.rfid"
        old = b"Filetype: Flipper RFID key\r\nVersion: 1\r\nKey type: I40134\r\nData: 00 00 00\r\n"
        archive.write_bytes(old)
        report = run("file_info", archive.name)
        assert "Indala26\nLegacy I40134 converted" in report and "00 00" not in report
        assert "Version  1\nStored  4 bytes" in report
        assert archive.read_bytes() == old
        archive.unlink()
        folder = "Bench A/Café"
        nested = ("folder", folder)
        run("mkdir", "Bench A")
        run("mkdir", folder)
        run("mkdir", folder, failure="already exists")
        assert "[folder] Bench A" in run("browse")
        assert "Bench A/Café" in run("folder", "Bench A", "browse")
        raw = "Stats.RAW"
        (root / folder / raw).write_bytes(b"invalid")
        run(*nested, "raw_analyze", raw, failure="Inspect with rfid folder 'Bench A/Café' file_info Stats.RAW")
        assert "Issue  Short header\nOffset  7 bytes" in run(*nested, "file_info", raw)
        sample = struct.pack("<IIffI", 0x4C464952, 1, 125000, 0.5, 2048) + struct.pack("<IBB", 2, 1, 4)
        (root / folder / raw).write_bytes(sample)
        assert raw in run(*nested, "raw_list")
        assert "Page 1  Row 1" in run(*nested, "raw_locate", raw)
        assert "> [folder] Bench A" in run("raw_locate", "Bench A")
        run(*nested, "raw_locate", "stats.raw", failure="missing file")
        assert "Pairs  1" in run(*nested, "raw_analyze", raw)
        header = run(*nested, "file_info", raw)
        assert "Header  RAW v1\nSize  26 bytes" in header
        assert "Carrier  125000 Hz\nDuty  50.0%\nBlock limit  2048 bytes\nBody  Not checked" in header
        run("file_info", raw, failure="missing file")
        assert folder + "/" + raw == run("search", "sTaTs")
        assert "No matching" in run("search", "sTaTs", raw, folder)
        for i in range(9):
            (root / f"Test{i}.rfid").write_text("test file only\n")
        name = "Test8.rfid"
        assert "Next  rfid browse Test6.rfid" in run("browse")
        assert run("browse", "Test6.rfid").split() == ["Test7.rfid", name]
        assert "Page 2  Row 2" in run("locate", name)
        assert "Next  rfid search test Test3.rfid" in run("search", "test")
        info = run("file_info", name)
        assert "Size  15 bytes" in info and "test file only" not in info
        assert name in run("pin", name)
        assert "2 " + folder in run(*nested, "pin", raw)
        assert "> 1 " + folder in run(*nested, "fav_up", raw)
        assert "> 2 " + folder in run(*nested, "fav_down", raw)
        assert "Moved to " + folder in run("move", name, folder, "--confirm")
        renamed = "Renamed.rfid"
        run(*nested, "rename", name, renamed, "--confirm")
        assert folder + "/" + renamed in run("favorites", "1")
        run(*nested, "move", renamed, "/", "--confirm")
        assert (root / renamed).read_text() == "test file only\n"
        run("rename", renamed, "Test0.rfid", "--confirm", failure="already exists")
        assert renamed in run(*nested, "unpin", raw)
        run("delete", renamed, "--confirm")
        assert not (root / renamed).exists() and run("favorites") == "No favorites."
        assert (root / folder / raw).read_bytes() == sample
        run(*nested, "pin", raw)
        changed = "New name.raw"
        assert folder + "/" + changed in run(*nested, "raw_rename", raw, changed, "--confirm")
        assert changed in run("favorites") and (root / folder / changed).read_bytes() == sample
        assert folder + "/" + changed in run(*nested, "raw_delete", changed, "--confirm")
        assert not (root / folder / changed).exists() and run("favorites") == "No favorites."
        run(*nested, "raw_delete", changed, "--confirm", failure="missing file")
    with runner("--raw-live", cwd=tmp / "interrupt") as worker:
        path = tmp / "interrupt/rfid/Bench.raw"
        previous = path.read_bytes()
        for words in (["raw_list"], ["raw_locate", "Bench.raw"], ["raw_analyze", "Bench.raw"]):
            request = rfid_maintenance.prepare(words)
            output, progress = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(progress):
                try:
                    rfid_maintenance.execute(Worker(), request, cancelled=lambda: "Starting" in progress.getvalue())
                except InterruptedError as error:
                    assert "resources released" in str(error)
                else:
                    raise AssertionError("P4 did not cancel analysis")
            assert "resources still held" in progress.getvalue() and not output.getvalue()
            assert path.read_bytes() == previous
    print("PASS: Python RFID maintenance against the P4 worker, library and fragmented transport fixtures")


def transport_headers(tmp):
    # Build only the transport callbacks. Do not start either host stack.
    ble = (P4_LINK / "host_link_ble.c").read_text()
    cdc = (P4_LINK / "host_link_cdc.c").read_text()
    core = (P4_LINK / "host_link.c").read_text()
    gatt = (C5_LINK / "host_link_gatt.c").read_text()

    def function(source, name):
        start = source.index(name + "(")
        if ";" in source[start:source.index("{", start)]:
            start = source.index(name + "(", start + len(name))
        end = source.index("\n}", start) + 2
        return source[start:end] + "\n"

    def defines(source, *names):
        lines = source.splitlines(keepends=True)
        return "".join(next(line for line in lines if line.startswith("#define " + name + " "))
                       for name in names)

    (tmp / "rfid_session_sizes.h").write_text(
        NOTICE + defines(core, "HOST_LINK_MAX_FRAME", "HOST_LINK_BODY_HDR"))
    (tmp / "rfid_session_callbacks.h").write_text(
        NOTICE + "".join(function(core, signature) for signature in (
            "static void parse_bytes", "static void process_frame", "static void handle_hello",
            "static void emit_frame", "static void\nsend_resp")))
    (tmp / "rfid_transport_types.h").write_text(
        NOTICE + defines(core, "HOST_LINK_MAX_FRAME", "HOST_LINK_BODY_HDR") +
        defines(gatt, "HOST_PREFERRED_MTU") +
        defines(cdc, "HOST_LINK_CDC_ITF", "HOST_LINK_CDC_RX_CHUNK",
                "HOST_LINK_CDC_FLUSH_MS", "HOST_LINK_CDC_MAX_STALLS") +
        defines(ble, "BLE_RX_FRAME_MAX", "BLE_SPI_TIMEOUT_MS", "BLE_CHUNK_PAYLOAD_MAX",
                "BLE_MAX_CHUNKS") +
        ble[ble.index("typedef struct {"):ble.index("} ble_reassembly_t;") + len("} ble_reassembly_t;")] + "\n")
    (tmp / "rfid_transport_callbacks.h").write_text(
        NOTICE + function(ble, "static void ble_write") + function(ble, "static void on_rx_stream") +
        function(cdc, "static void cdc_rx_cb") + function(cdc, "static void write_locked") +
        function(cdc, "static void cdc_write") + function(gatt, "void host_link_gatt_notify"))
    (tmp / "freertos/semphr.h").write_text(NOTICE + """#pragma once
#include <assert.h>
#include <stdbool.h>
typedef bool *SemaphoreHandle_t;
#define pdTRUE 1
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) {static bool lock;return &lock;}
static inline void vSemaphoreDelete(SemaphoreHandle_t lock) {assert(lock && !*lock);}
static inline int xSemaphoreTake(SemaphoreHandle_t lock,unsigned ticks) {
  assert(lock && !*lock && ticks);*lock=true;return pdTRUE;
}
static inline void xSemaphoreGive(SemaphoreHandle_t lock) {assert(lock && *lock);*lock=false;}
""")
    (tmp / "spi_bridge.h").write_text(NOTICE + """#pragma once
#include "spi_protocol.h"
bool spi_bridge_stream_is_enabled(spi_id_t);
void spi_bridge_stream_enable(spi_id_t,bool);
bool spi_bridge_stream_push(spi_id_t,const uint8_t *,uint8_t);
""")


def build_interop(tmp):
    """Compile the isolated P4 worker and C5 callbacks for protocol clients."""
    (tmp / "freertos").mkdir()
    stubs = {
      "sdkconfig.h": "#define CONFIG_FATFS_API_ENCODING_UTF_8 1\n",
      "esp_attr.h": "#define EXT_RAM_BSS_ATTR\n",
      "esp_log.h": ("#pragma once\nstatic inline void test_log(const char *tag, const char *format, ...) "
                    "{(void)tag;(void)format;}\n" +
                    "".join(f"#define ESP_LOG{level}(...) test_log(__VA_ARGS__)\n" for level in "DEIW")),
      "esp_heap_caps.h": "#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1U\n#define MALLOC_CAP_8BIT 2U\nvoid *heap_caps_malloc(size_t,unsigned);\nvoid *heap_caps_calloc(size_t,size_t,unsigned);\n",
      "freertos/FreeRTOS.h": "#pragma once\n#include <pthread.h>\n#define portMUX_TYPE pthread_mutex_t\n#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER\n#define portENTER_CRITICAL(p) pthread_mutex_lock(p)\n#define portEXIT_CRITICAL(p) pthread_mutex_unlock(p)\n#define pdPASS 1\n#define pdMS_TO_TICKS(ms) (ms)\n",
      "freertos/task.h": "void vTaskDelay(unsigned);\nvoid vTaskDelete(void *);\nint xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned,void*,unsigned);\n",
      "esp_random.h": "#include <stdint.h>\nstatic inline uint32_t esp_random(void){return 0xA5B607D8;}\n",
      "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
      "highboy_nfc_compat.h": "typedef struct {int unused;} hb_nfc_card_data_t;\n",
      "esp_rom_crc.h": "#include <stdint.h>\nstatic inline uint16_t esp_rom_crc16_le(uint16_t c,const uint8_t *b,uint32_t n){(void)b;(void)n;return c;}\n",
      "vfs_sdcard.h": "#include <stdbool.h>\nbool vfs_sdcard_try_acquire(void);\nbool vfs_sdcard_is_mounted(void);\nvoid vfs_sdcard_release(void);\n",
      "storage_mkdir.h": "int storage_mkdir_recursive(const char *);\n",
      "power_manager.h": "int power_manager_no_sleep_acquire(void);\nint power_manager_no_sleep_release(void);\n",
      "rf_frontend.h": "#define RF_FRONTEND_LF_125KHZ 1\nint rf_frontend_reserve(int);\nint rf_frontend_unreserve(int);\nvoid rf_frontend_begin_lf_shutdown(void);\n",
      "sys_prio.h": "#define SYS_PRIO_SERVICE_LO 4\n#define SYS_CORE_RADIO 0\n",
    }
    for name, data in stubs.items(): (tmp / name).write_text(NOTICE + data)
    flags=[os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", "-Wno-misleading-indentation", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", "-I", str(tmp), "-I", str(SERVICE / "include"), "-I", str(ROOT / "firmware_p4/components/Drivers/lf_rfid/include")]
    flags.extend(["-I", str(ROOT / "firmware_p4/components/Drivers/led/include"),
                  "-I", str(IDF / "components/esp_common/include"),
                  "-I", str(SERVICE.parent / "sys_time/include")])
    subprocess.run([*flags, str(SERVICE / "rfid_service.c"), str(SERVICE / "rfid_config.c"),
                    str(SERVICE / "rfid_timing.c"), str(SERVICE / "rfid_text.c"),
                    str(ROOT / "tools/highboy/tests/rfid_service_test.c"), "-o", str(tmp / "test")], check=True, timeout=60)
    subprocess.run([str(tmp / "test")], check=True, timeout=60)
    # Final power-off latches admission until reboot. Each process models one boot.
    for case in ("creating", "create-failed", "running", "listing", "releasing", "manual"):
        subprocess.run([str(tmp / "test"), case], check=True, timeout=10)

    # Link the browser codec to the real P4 worker and filesystem with only the SD root redirected.
    file_header = (SERVICE / "include/rfid_file.h").read_text()
    assert file_header.count('"/sdcard"') == 1
    (tmp / "rfid_file.h").write_text(file_header.replace('"/sdcard"', '"."'))
    (tmp / "rfid_service.h").write_text((SERVICE / "include/rfid_service.h").read_text())
    fixtures = ROOT / "tools/highboy/tests"
    flags += ["-I", str(SERVICE.parent / "spi_bridge/include"),
              "-I", str(SERVICE.parent / "host_link/include")]
    sources = [SERVICE / name for name in ("rfid_service.c", "rfid_file.c", "rfid_favorites.c",
                                          "rfid_protocol.c", "rfid_config.c",
                                          "rfid_program.c", "rfid_bits.c", "rfid_modem.c",
                                          "rfid_timing.c", "rfid_text.c")]
    sources += sorted((SERVICE / "protocols").glob("*.c"))
    sources += [SERVICE.parent / "host_link/host_link_rfid.c", fixtures / "rfid_interop.c"]
    transport_headers(tmp)
    (tmp / "driver").mkdir()
    (tmp / "rmt_fake.h").write_text((fixtures / "rfid_rmt_fake.h").read_text())
    for driver in ("rmt_rx", "rmt_tx"):
        (tmp / f"driver/{driver}.h").write_text(NOTICE + '#include "rmt_fake.h"\n')
    (tmp / "driver/gpio.h").write_text(NOTICE + "#pragma once\ntypedef int gpio_num_t;\n"
        "#define GPIO_MODE_OUTPUT 1\n#define GPIO_PULLDOWN_ONLY 2\n"
        "int gpio_set_level(int,int);\nint gpio_set_pull_mode(int,int);\nint gpio_set_direction(int,int);\n")
    flags.extend(["-I", str(ROOT / "firmware_p4/components/Drivers/pins/include"),
                  "-I", str(ROOT / "firmware_p4/components/Drivers/lf_rfid")])
    for header, extra in {
        "freertos/FreeRTOS.h": "#define portENTER_CRITICAL_ISR portENTER_CRITICAL\n#define portEXIT_CRITICAL_ISR portEXIT_CRITICAL\n",
        "freertos/task.h": "typedef void *TaskHandle_t;\nTaskHandle_t xTaskGetCurrentTaskHandle(void);\n",
        "esp_heap_caps.h": "void *heap_caps_aligned_alloc(size_t,size_t,unsigned);\n",
        "rf_frontend.h": "bool rf_frontend_is_lf_shutting_down(void);\nbool rf_frontend_can_access(int);\nbool rf_frontend_owns_reservation(int);\nint rf_frontend_claim(int);\nvoid rf_frontend_release(int);\n",
    }.items():
        with (tmp / header).open("a") as stub:
            stub.write(extra)
    # Use the same SDK counter fakes as the driver's failure-injection tests.
    (tmp / "lf_counter.c").write_text(counter_fixture)
    radio = ["-DLF_COUNTER_INTEROP", str(tmp / "lf_counter.c"),
             str(ROOT / "firmware_p4/components/Drivers/lf_rfid/lf_rfid_rmt.c"),
             str(fixtures / "rfid_diagnostic_rmt.c")]
    transport = ["-I", str(C5_LINK / "include"), str(C5_LINK / "host_transport.c"),
                 str(fixtures / "rfid_transport.c")]
    editor = IDF / "components/console/linenoise"
    (tmp / "linenoise.c").write_bytes(patched_source((editor / "linenoise.c").read_bytes()))
    (tmp / "esp_console.h").write_text(NOTICE + """#pragma once
#include <sys/types.h>
#include "linenoise/linenoise.h"
void esp_console_get_completion(const char *, linenoiseCompletions *);
const char *esp_console_get_hint(const char *, int *, int *);
""")
    subprocess.run([flags[0], "-std=gnu11", "-DCONFIG_IDF_TARGET_LINUX=1", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I", str(editor), "-c", str(tmp / "linenoise.c"),
                    "-o", str(tmp / "editor.o")], check=True, timeout=60)
    console = ["-I", str(SERVICE.parent / "console/include"), "-I", str(editor.parent),
               str(tmp / "editor.o"), str(SERVICE.parent / "console/console_editor.c"),
               str(SERVICE.parent / "console/commands/cmd_rfid_native.c"),
               str(IDF / "components/console/split_argv.c")]
    pairing = pairing_objects(tmp, flags[0])
    subprocess.run([*flags, *console, *transport, *radio, *map(str, sources),
                    str(fixtures / "rfid_session.c"), *pairing, "-lm", "-o", str(tmp / "interop")],
                   check=True, timeout=60)
    return fixtures, stubs, flags, sources, file_header


def check_service(tmp):
    fixtures, stubs, flags, sources, file_header = build_interop(tmp)
    # Cross three scan yields so the editor can interrupt a real directory and a file read.
    interrupt_dir = tmp / "interrupt" / "rfid"
    interrupt_dir.mkdir(parents=True)
    for index in range(200):
        (interrupt_dir / f"{index}.raw").touch()
    sample = struct.pack("<IIffI", 0x4C464952, 1, 125000, 0.5, 2048) + struct.pack("<IBB", 2, 1, 4) * 200
    (interrupt_dir / "Bench.raw").write_bytes(sample)
    check_maintenance(tmp)
    interrupted = subprocess.run([str(tmp / "interop"), "--interrupt"], cwd=interrupt_dir.parent, check=True,
                                 stdout=subprocess.PIPE, timeout=10, text=True).stdout
    assert (interrupt_dir / "Bench.raw").read_bytes() == sample
    assert interrupted.count("Stop requested. Use rfid job to confirm release.") == 5, interrupted
    assert interrupted.count("RFID cancelled. Resources released.") == 5, interrupted
    assert interrupted.count("stage=8 active=0 error=ESP_OK cleanup=ESP_OK") == 5, interrupted
    assert "operation=17 stage=8" in interrupted and "operation=18 stage=8" in interrupted
    assert "operation=26 stage=8" in interrupted and "Located entry" not in interrupted
    assert "Carrier  " not in interrupted and "Pairs  " not in interrupted
    assert interrupted.count("RFID busy.") == 1, interrupted
    assert interrupted.count("LF output high. Check GPIO2 and GPIO11 before retrying.") == 1, interrupted
    assert interrupted.count("LF field OFF") == 1, interrupted
    assert interrupted.index("LF output high") < interrupted.index("LF field OFF"), interrupted
    print("PASS: UART Ctrl+C during Field, RAW scan, locate and analysis, cleanup, reentry and shutdown refusal")
    # The short first part finishes before the worker pauses inside the second file.
    (interrupt_dir / "Bench.ask.raw").write_bytes(sample[:26])
    (interrupt_dir / "Bench.psk.raw").write_bytes(sample)
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop"), "--raw-live"],
                   cwd=interrupt_dir.parent, check=True, timeout=15)
    assert (interrupt_dir / "Bench.raw").read_bytes() == sample
    assert (interrupt_dir / "Bench.ask.raw").read_bytes() == sample[:26]
    assert (interrupt_dir / "Bench.psk.raw").read_bytes() == sample
    assert len(list(interrupt_dir.iterdir())) == 203
    print("PASS: RAW scan, file and second-part cancellation, reentry, disconnect and retired ticket through BLE/USB fixtures")
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop")],
                   cwd=tmp, check=True, timeout=30)
    assert not any((tmp / "rfid").iterdir())
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop"),
                    "--diagnostics"], cwd=tmp, check=True, timeout=30)
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop"),
                    "--outputs"], cwd=tmp, check=True, timeout=30)
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop"),
                    "--live"], cwd=tmp, check=True, timeout=30)
    subprocess.run(["node", str(fixtures / "rfid_interop.mjs"), str(tmp / "interop"),
                    "--shutdown"], cwd=tmp, check=True, timeout=30)
    assert not any((tmp / "rfid").iterdir())

    # Repeat through the P4 code page and pinned FatFS, with no filesystem access outside RAM.
    volume = tmp / "volume"
    component = prepare(IDF, volume / "components/Service/fatfs")
    ram_disk_headers(volume, encoding="ANSI_OEM", dynamic_buffers=True)
    (volume / "freertos/FreeRTOS.h").write_text(NOTICE + stubs["freertos/FreeRTOS.h"])
    (volume / "rfid_file.h").write_text(file_header.replace('"/sdcard"', '"0:"'))
    files = (SERVICE.parent / "host_link/host_link_files.c").read_text()
    (volume / "host_link_files.c").write_text(files.replace('"/sdcard"', 'RFID_FILE_VOLUME'))
    (volume / "rfid_service.h").write_text((SERVICE / "include/rfid_service.h").read_text())
    (volume / "ram_disk.h").write_text(ram_disk_source())
    # Compile the actual VFS flag and error mappings, including FR_NO_PATH -> ENOENT.
    vfs = (component / "vfs/vfs_fat.c").read_text()
    mapping = vfs[vfs.index("static int fat_mode_conv("):vfs.index("static void file_cleanup(")]
    (volume / "fat_vfs.h").write_text(NOTICE + vfs[:vfs.index("#include")] + mapping)
    fat_flags = [flags[0], "-I", str(volume), "-I", str(component / "src"),
                 "-I", str(SERVICE), "-DRFID_TEST_FATFS=1", *flags[1:]]
    fat_sources = [s for s in sources if s.name != "rfid_file.c"]
    fat_sources.extend([fixtures / "rfid_fatfs.c", component / "src/ff.c",
                        component / "src/ffunicode.c"])
    subprocess.run([*fat_flags, *map(str, fat_sources), "-lm", "-o", str(volume / "interop")],
                   check=True, timeout=60)
    for filesystem in ("fat16", "fat32", "exfat"):
        for scenario in ("empty", "conflict", "library", "historical", "archive", "archive-pages", "full"):
            subprocess.run(["node", str(fixtures / "rfid_interop.mjs"),
                            str(volume / "interop"), filesystem, scenario],
                           cwd=volume, check=True, timeout=30)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="rfid-service-") as directory:
        check_service(Path(directory))
