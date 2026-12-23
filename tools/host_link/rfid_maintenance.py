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

"""RFID library, memory plans and diagnostics for the authenticated Host Link tester."""

from dataclasses import dataclass
import shlex
import struct
import sys
import time


CATEGORY = 0x13
START, POLL, STOP, CATALOG = 0x20, 0x21, 0x22, 0x23
SUGGEST, TIMER = 0x25, 0x26
LIST, DELETE, RENAME, FIELD, PREPARE = 5, 6, 7, 13, 15
SIGNAL, LAYOUT, CONFIG = 10, 11, 12
SIGNAL_MODES = {"ask": 253, "psk": 254}
SIGNAL_MS = 2000
REPORT_IN_USE = 0x524601
AUTO, EM4305 = 255, 1
LOCATE, RAW_LIST, RAW_ANALYZE, FILE_INFO, SEARCH, MKDIR, MOVE, FAVORITES = range(16, 24)
RAW_RENAME, RAW_DELETE, RAW_LOCATE = 24, 25, 26
RAW_CAPTURE, RAW_EMULATE, EM4305_READ, EM4305_WRITE = 28, 29, 30, 31
LOCATIONS = (LOCATE, RAW_LOCATE)
LISTINGS = (LIST, RAW_LIST, *LOCATIONS)
STARTING, MEASURING, STOPPING, DONE, CANCELLED, FAILED = 1, 2, 6, 7, 8, 9
WINDOW_MS, FIELD_DEFAULT_MS, FIELD_MAX_MS = 100, 5000, 120000
FIELD_MIN_HZ, FIELD_MAX_HZ = 80000, 200000
PROTOCOLS, PAGE_SIZE, PATHS, FAVORITE_MAX, ENTRY_MAX = 26, 8, 4, 32, 4096
NAME_MAX, REPORT_MAX = 63, 383
FAT_CASE = str.maketrans("ÄÅÆÇÉÑÖÜΣΦ", "äåæçéñöüσφ")
POLL_INTERVAL, JOB_TIMEOUT, RELEASE_TIMEOUT = 0.2, 60, 8
HEADER = struct.Struct("<4BIiiI4B")
SAMPLE = struct.Struct("<IIIHHBBH")
ACTIONS = ("favorites", "pin", "unpin", "fav_up", "fav_down")
STYLES = ("token", "date", "date-first", "words", "words-first")
FOLDER_COMMANDS = ("browse", "locate", "raw_list", "raw_locate", "raw_analyze", "file_info",
                   "move", "rename", "delete", "raw_rename", "raw_delete", *ACTIONS[1:])
CONFIRM_COMMANDS = ("move", "rename", "delete", "raw_rename", "raw_delete")
REQUIRES_CONFIRMATION = (*CONFIRM_COMMANDS, "em4305_write")
HELP = {
    "catalog": "catalog — protocol IDs and labels",
    "name": "name [token|date|date-first|words|words-first] ID — suggest a filename",
    "timer": "timer HZ DUTY_PERMILLE | timer ticks DIVIDER_Q8 HIGH_TICKS — preview only",
    "detect": "detect [MS] — passive external field check, 100..120000 ms in 100 ms steps",
    "layout": "layout ID — memory plan for a catalog protocol, no RF",
    "config": "config em4305 — activate the field once to check public settings",
    "signal": "signal ask|psk [FILE.txt] — activate the field for 2 s, optionally save statistics",
    "raw_capture": "raw_capture ask|psk FILE.ask.raw [MS] — capture Flipper-compatible RAW in the archive",
    "raw_emulate": "raw_emulate FILE.raw [MS] — replay an archived RAW file",
    "em4305_read": "em4305_read WORD PASSWORD — authenticated EM4305 memory read",
    "em4305_write": "em4305_write WORD DATA PASSWORD --confirm — authenticated EM4305 memory write",
    "prepare": "prepare — check or create the library root",
    "browse": "browse [AFTER] — records and folders",
    "locate": "locate ENTRY — page containing an exact visible name",
    "raw_locate": "raw_locate ENTRY — exact RAW filename or folder without analysis",
    "raw_list": "raw_list [AFTER] — RAW files and folders",
    "raw_analyze": "raw_analyze FILE — aggregate statistics only",
    "raw_rename": "raw_rename FILE NEW_FILE --confirm — rename a RAW file in place",
    "raw_delete": "raw_delete FILE --confirm — delete a RAW file",
    "file_info": "file_info FILE — size, format and modification time",
    "search": "search TEXT [AFTER_FILE [AFTER_FOLDER]] — search all folders",
    "mkdir": "mkdir PATH — create one folder under an existing parent",
    "move": "move FILE DEST_FOLDER --confirm — use / for the library root",
    "rename": "rename FILE NEW_FILE --confirm — rename a record in its folder",
    "delete": "delete FILE --confirm — delete a saved record",
    "favorites": "favorites [PAGE] — ordered shortcuts, pages 1 to 8",
    "pin": "pin FILE — add a favorite",
    "unpin": "unpin FILE — remove a favorite, keeping the file",
    "fav_up": "fav_up FILE — move a favorite up",
    "fav_down": "fav_down FILE — move a favorite down",
    "folder": "folder PATH " + "|".join(FOLDER_COMMANDS) + " [args]",
}
OPERATIONS = {
    "browse": LIST, "delete": DELETE, "rename": RENAME, "prepare": PREPARE,
    "locate": LOCATE, "raw_list": RAW_LIST, "raw_locate": RAW_LOCATE, "raw_analyze": RAW_ANALYZE,
    "raw_rename": RAW_RENAME, "raw_delete": RAW_DELETE,
    "file_info": FILE_INFO, "search": SEARCH, "mkdir": MKDIR, "move": MOVE,
    **dict.fromkeys(ACTIONS, FAVORITES),
}
RESPONSES = {1: "busy", 2: "device error", 3: "unsupported", 4: "invalid argument"}
STAGES = {STARTING: "Starting", MEASURING: "Measuring", STOPPING: "Stopping", DONE: "Completed",
          CANCELLED: "Cancelled", FAILED: "Failed"}


@dataclass(frozen=True)
class Request:
    command: str
    opcode: int
    payload: bytes
    operation: int = -1
    folder: str = ""
    name: str = ""
    argument: str = ""
    timeout_ms: int = 0

    @property
    def changes_storage(self):
        return (self.operation in (PREPARE, MKDIR, RAW_CAPTURE) or
                self.command in (*CONFIRM_COMMANDS, *ACTIONS[1:]) or
                (self.operation == SIGNAL and bool(self.name)))


def _require(condition, message="Invalid RFID response"):
    if not condition:
        raise ValueError(message)


def _number(text, minimum, maximum):
    _require(text.isascii() and text.isdecimal() and len(text) <= 10 and
             minimum <= int(text) <= maximum, f"Expected {minimum} to {maximum}")
    return int(text)


def _hex32(text):
    _require(text.isascii() and 1 <= len(text) <= 8 and
             all(ch in "0123456789abcdefABCDEF" for ch in text),
             "Expected a 32-bit hexadecimal word")
    return int(text, 16)


def _part(value, *, pattern=False, record=False):
    _require(0 < len(value.encode()) <= NAME_MAX and
             not any(ch in '/\\:"*?<>|' or ord(ch) < 32 or 127 <= ord(ch) <= 159 for ch in value),
             "Invalid RFID text or path component")
    if not pattern:
        _require(not value.startswith(".") and (record or
                 not (value.startswith(" ") or value.endswith((".", " ")))), "Invalid RFID name")
    return value


def _fold(value):
    return value.encode().lower()


def _path_key(value):
    return _fold(value.translate(FAT_CASE))


def _folder(value, *, writable=False):
    _require(len(value.encode()) <= NAME_MAX, "RFID folder exceeds 63 UTF-8 bytes")
    for component in value.split("/") if value else ():
        _part(component)
        _require(component != "assets" and not (writable and _fold(component) == b"assets"),
                 "Reserved RFID folder")
    return value


def _file(value, suffix=None):
    raw = _fold(value).endswith(b".raw")
    _part(value, record=not raw)
    _require(_fold(value).endswith(suffix or (b".rfid", b".raw")), "Expected an RFID filename")
    return value


def _cursor(value, folder, raw):
    suffix = b".raw" if raw else b".rfid"
    if _fold(value).endswith(suffix):
        _file(value, suffix)
    else:
        _part(value)
        _folder(_join(folder, value))
    return value


def _join(folder, name):
    return f"{folder}/{name}" if folder else name


def prepare(words):
    """Validate before opening a port, scanning or requesting the pairing secret."""
    _require(words and words[0] in HELP, "Unknown RFID maintenance command")
    command, *args = words
    folder = name = argument = ""
    if command == "folder":
        _require(len(args) >= 2 and args[0] and args[1] in FOLDER_COMMANDS, HELP["folder"])
        folder, command, *args = args
        _folder(folder, writable=command in ACTIONS or command in CONFIRM_COMMANDS)
    usage = HELP[command]
    if command == "catalog":
        _require(not args, usage)
        return Request(command, CATALOG, b"\x02")
    if command == "name":
        _require(len(args) == 1 or (len(args) == 2 and args[0] in STYLES), usage)
        style = STYLES.index(args[0]) if len(args) == 2 else 0
        protocol = _number(args[-1], 0, PROTOCOLS - 1)
        return Request(command, SUGGEST, bytes([2, protocol, style] if style else [1, protocol]))
    if command == "timer":
        ticks = len(args) == 3 and args[0] == "ticks"
        _require(len(args) == 2 or ticks, usage)
        first = _number(args[-2], 571, 1280) if ticks else _number(args[-2], 62500, 140000)
        second = _number(args[-1], 26, 230) if ticks else _number(args[-1], 100, 900)
        return Request(command, TIMER, struct.pack("<BBIH", 1, ticks, first, second))
    if command == "detect":
        _require(len(args) <= 1, usage)
        duration = _number(args[0], WINDOW_MS, FIELD_MAX_MS) if args else FIELD_DEFAULT_MS
        _require(duration % WINDOW_MS == 0, usage)
        payload = struct.pack("<4BII", 1, FIELD, 255, 0, duration, 0)
        return Request(command, START, payload, FIELD, timeout_ms=duration)
    if command == "layout":
        _require(len(args) == 1, usage)
        protocol = _number(args[0], 0, PROTOCOLS - 1)
        return Request(command, START, struct.pack("<4BII", 1, LAYOUT, protocol, 0, 0, 0), LAYOUT)
    if command == "config":
        _require(args == ["em4305"], usage)
        return Request(command, START, struct.pack("<4BII", 1, CONFIG, AUTO, EM4305, 0, 0), CONFIG)
    if command == "signal":
        _require(len(args) in (1, 2) and args[0] in SIGNAL_MODES, usage)
        if len(args) == 2:
            name = _part(args[1], record=True)
            _require(name.endswith(".txt"), "Expected a new .txt report name")
        encoded = name.encode()
        payload = struct.pack("<4BI4B", 1, SIGNAL, SIGNAL_MODES[args[0]], 0, SIGNAL_MS,
                              0, len(encoded), 0, 0)
        return Request(command, START, payload + encoded, SIGNAL, name=name,
                       argument=args[0], timeout_ms=SIGNAL_MS)
    if command == "raw_capture":
        _require(len(args) in (2, 3) and args[0] in SIGNAL_MODES, usage)
        suffix = b".psk.raw" if args[0] == "psk" else b".ask.raw"
        name = _file(args[1], suffix)
        timeout = _number(args[2], WINDOW_MS, FIELD_MAX_MS) if len(args) == 3 else 30000
        _require(timeout % WINDOW_MS == 0, usage)
        encoded = name.encode()
        payload = struct.pack("<4BI4B", 3, RAW_CAPTURE, SIGNAL_MODES[args[0]], 0, timeout,
                              0, len(encoded), 0, 1)
        return Request(command, START, payload + encoded, RAW_CAPTURE, name=name,
                       argument=args[0], timeout_ms=timeout)
    if command == "raw_emulate":
        _require(len(args) in (1, 2), usage)
        name = _file(args[0], b".raw")
        timeout = _number(args[1], WINDOW_MS, FIELD_MAX_MS) if len(args) == 2 else 30000
        _require(timeout % WINDOW_MS == 0, usage)
        encoded = name.encode()
        payload = struct.pack("<4BI4B", 3, RAW_EMULATE, AUTO, 0, timeout,
                              0, len(encoded), 0, 1)
        return Request(command, START, payload + encoded, RAW_EMULATE, name=name,
                       timeout_ms=timeout)
    if command in ("em4305_read", "em4305_write"):
        is_write = command == "em4305_write"
        _require(len(args) == (4 if is_write else 2) and
                 (not is_write or args[-1] == "--confirm"), usage)
        address = _number(args[0], 0, 15)
        password = _hex32(args[2] if is_write else args[1])
        data = _hex32(args[1]) if is_write else None
        argument = struct.pack("<IB", password, address)
        if is_write:
            argument += struct.pack("<I", data)
        operation = EM4305_WRITE if is_write else EM4305_READ
        payload = struct.pack("<4BI4B", 1, operation, AUTO, EM4305, 30000,
                              len(argument), 0, 0, 0)
        return Request(command, START, payload + argument, operation,
                       argument=f"word {address}", timeout_ms=30000)
    operation = OPERATIONS[command]
    extra = b""
    if operation == PREPARE:
        _require(not args, usage)
    elif operation == MKDIR:
        _require(len(args) == 1 and args[0], usage)
        folder = _folder(args[0], writable=True)
    elif operation in LISTINGS:
        _require(len(args) in ((1,) if operation in LOCATIONS else (0, 1)), usage)
        if args:
            name = _cursor(args[0], folder, operation in (RAW_LIST, RAW_LOCATE))
    elif operation == SEARCH:
        _require(1 <= len(args) <= 3, usage)
        argument = _part(args[0], pattern=True)
        extra = argument.encode()
        if len(args) >= 2:
            name = _file(args[1])
            _require(_fold(argument) in _fold(name), "Cursor must match the search")
        if len(args) == 3:
            _require(args[2], usage)
            folder = _folder(args[2])
    elif operation == FAVORITES:
        page = 0
        if command == "favorites":
            _require(len(args) <= 1, usage)
            if args:
                page = _number(args[0], 1, FAVORITE_MAX // PATHS) - 1
        else:
            _require(len(args) == 1, usage)
            name = _file(args[0])
        extra = bytes([ACTIONS.index(command), page])
    elif command in CONFIRM_COMMANDS:
        _require(len(args) == (2 if operation in (DELETE, RAW_DELETE) else 3) and args[-1] == "--confirm", usage)
        suffix = b".raw" if operation in (RAW_RENAME, RAW_DELETE) else b".rfid"
        name = _file(args[0], None if operation == MOVE else suffix)
        if operation == MOVE:
            _require(args[1], usage)
            argument = _folder("" if args[1] == "/" else args[1], writable=True)
            _require(_path_key(argument) != _path_key(folder), "Choose a different folder")
        elif operation in (RENAME, RAW_RENAME):
            argument = _file(args[1], suffix)
            _require(_path_key(name) != _path_key(argument), "Choose a different filename")
        extra = argument.encode()
    else:
        _require(len(args) == 1, usage)
        name = _file(args[0], b".raw" if operation == RAW_ANALYZE else None)
    version = 1 if operation == PREPARE or (not folder and operation in (RENAME, DELETE)) else 2
    file_bytes, parent = name.encode(), folder.encode()
    payload = struct.pack("<4BI4B", version, operation, 255, 0, 0,
                          len(extra), len(file_bytes), len(parent), 0)
    return Request(command, START, payload + extra + file_bytes + parent, operation, folder, name, argument)


class _Reader:
    def __init__(self, data):
        self.data = data
        self.offset = 0

    def take(self, count):
        end = self.offset + count
        _require(end <= len(self.data), "Truncated RFID response")
        block = self.data[self.offset:end]
        self.offset = end
        return block

    def byte(self):
        return self.take(1)[0]

    def text(self, limit=NAME_MAX, *, report=False):
        size = int.from_bytes(self.take(2 if report else 1), "little")
        _require(size <= limit, "Oversized RFID text")
        value = self.take(size).decode()
        _require(all(ch.isprintable() or (report and ch == "\n") for ch in value),
                 "Invalid RFID display text")
        return value

    def finish(self):
        _require(self.offset == len(self.data), "Unexpected trailing RFID data")


def _catalog(data, version):
    reader = _Reader(data)
    _require(reader.byte() == version and reader.byte() == PROTOCOLS, "Invalid RFID catalog")
    names, lines = set(), []
    for index in range(PROTOCOLS):
        ident, size, flags = reader.take(3)
        name = reader.text(20)
        _require(ident == index and 1 <= size <= 32 and 1 <= flags <= 3 and
                 name and name not in names, "Invalid RFID catalog entry")
        names.add(name)
        label = reader.text(39) if version == 2 else ""
        mode = ("ASK", "PSK", "ASK / PSK")[flags - 1]
        lines.append(f"{ident:2d}  {name}  {size} bytes  {mode}" + (f"  {label}" if label else ""))
    reader.finish()
    return "\n".join(lines)


def _timer(request, data):
    _require(len(data) == 24 and data.startswith(request.payload), "Invalid RFID timer echo")
    _, ticks, first, second, hz, duty, timer_hz, timer_duty, divider, high = struct.unpack("<BBIHIHIHHH", data)
    _require(62500 <= hz <= 140000 and 100 <= duty <= 900 and
             571 <= divider <= 1280 and 26 <= high <= 230 and
             divider == (80000000 + hz // 2) // hz and timer_hz == (80000000 + divider // 2) // divider and
             high == (duty * 256 + 500) // 1000 and timer_duty == (high * 1000 + 128) // 256)
    if ticks:
        _require((divider, high, hz, duty) == (first, second, min(140000, timer_hz), timer_duty))
    else:
        _require((hz, duty) == (first, second))
    return (f"Target  {hz} Hz  {duty / 10:.1f}%\nDivider Q8  {divider}  High ticks  {high}\n"
            f"Timer model  {80000000 / divider:.4f} Hz  {100 * high / 256:.4f}%")


def _next(parts):
    return "Next  rfid " + shlex.join(parts)


def _listing(request, reader, mask, count, more):
    locate = request.operation in LOCATIONS
    raw = request.operation in (RAW_LIST, RAW_LOCATE)
    _require(not (mask >> count) and (not more or count == PAGE_SIZE))
    position, cursor = 0, request.name
    if locate:
        position = int.from_bytes(reader.take(2), "little")
        cursor = reader.text()
        _require(position % PAGE_SIZE < count and bool(cursor) == (position >= PAGE_SIZE) and
                 position - position % PAGE_SIZE + count + more <= ENTRY_MAX, "Invalid RFID location")
        if cursor:
            _cursor(cursor, request.folder, raw)
    lines = []
    for i in range(count):
        folder = bool(mask & (1 << i))
        name = reader.text()
        if folder:
            _part(name)
            _folder(_join(request.folder, name))
        else:
            _file(name, b".raw" if raw else b".rfid")
        _require(name.encode() > cursor.encode(), "RFID page did not advance")
        selected = locate and i == position % PAGE_SIZE
        if selected:
            _require(name == request.name, "RFID location changed")
        lines.append(("> " if selected else "  ") + ("[folder] " if folder else "") +
                     _join(request.folder, name))
        cursor = name
    if locate:
        lines.insert(0, f"Page {position // PAGE_SIZE + 1}  Row {position % PAGE_SIZE + 1}")
    if more:
        prefix = ["folder", request.folder] if request.folder else []
        lines.append(_next(prefix + ["raw_list" if raw else "browse", cursor]))
    return "\n".join(lines) or "No files."


def _paths(request, reader, count, more):
    _require(count <= PATHS and (not more or count == PATHS))
    favorites = request.operation == FAVORITES
    lines, seen = [], set()
    cursor = (request.folder.encode(), request.name.encode())
    if favorites:
        action, position, total = reader.take(3)
        start = position - position % PATHS
        _require(action == request.payload[12] and total <= FAVORITE_MAX and
                 (position < total if total else position == 0 and request.command in ("favorites", "unpin")) and
                 count == min(PATHS, total - start) and more == (total > start + PATHS) and
                 (action or position == request.payload[13] * PATHS) and
                 (request.command != "fav_up" or position + 1 < total) and
                 (request.command != "fav_down" or position > 0), "Invalid favorites page")
        lines.append(f"Favorites  {total}  Page {start // PATHS + 1}" if total else "No favorites.")
    for index in range(count):
        folder = _folder(reader.text(), writable=favorites)
        name = _file(reader.text())
        path = _join(folder, name)
        if favorites:
            key = _path_key(path)
            _require(key not in seen, "Duplicate RFID favorite")
            seen.add(key)
            selected = index + start == position
            if action:
                _require((key == _path_key(_join(request.folder, request.name))) ==
                         (selected and request.command != "unpin"), "Unexpected RFID favorite")
            lines.append(f"{'>' if selected else ' '} {start + index + 1} {path}")
        else:
            pair = (folder.encode(), name.encode())
            _require(pair > cursor and _fold(request.argument) in _fold(name), "Invalid RFID search result")
            lines.append(path)
            cursor = pair
    if more:
        if favorites:
            lines.append(_next(["favorites", str(start // PATHS + 2)]))
        else:
            lines.append(_next(["search", request.argument, name] + ([folder] if folder else [])))
    return "\n".join(lines) or "No matching files."


def _field_sample(request, reader, stage):
    target, measured, edges, duty, windows, present, reserved, adjustment = SAMPLE.unpack(
        reader.take(SAMPLE.size))
    limit = request.timeout_ms // WINDOW_MS
    _require(not (target or duty or reserved or adjustment) and windows <= limit and
             present == int(FIELD_MIN_HZ <= measured <= FIELD_MAX_HZ) and
             (windows or not (measured or edges)) and (stage != STARTING or not windows) and
             (stage != DONE or windows), "Invalid passive field sample")
    if not windows or stage != MEASURING:
        return ""
    state = "present" if present else "absent"
    return f"Window {windows}/{limit}  Field {state}  {measured} Hz  {edges} data edges"


def _diagnostic(request, report, pulses):
    if request.operation == SIGNAL:
        prefix = (f"Signal  {request.argument.upper()}\nWindow  {request.timeout_ms} ms\n"
                  f"Pulses  {pulses}\n")
        _require(report.startswith(prefix), "Signal mode, window or pulse count changed")
        if request.name:
            return f"Saved /sdcard/rfid/{request.name}\n{report}"
    elif request.operation in (CONFIG, EM4305_READ, EM4305_WRITE):
        _require(pulses and report.startswith("EM4305  Word "), "Invalid EM4305 report")
    elif request.operation == LAYOUT:
        _require(report.startswith("Plan  "), "Invalid memory plan")
    return report


def parse_status(request, ticket, data):
    reader = _Reader(data)
    version, stage, operation, flags, result, error, cleanup, pulses, mask, length, count, more = (
        HEADER.unpack(reader.take(HEADER.size)))
    _require(version == 1 and result == ticket and ticket and operation == request.operation and
             stage in STAGES and
             (stage != MEASURING or operation in (FIELD, CONFIG, SIGNAL, EM4305_READ, EM4305_WRITE)) and
             flags == int(stage < DONE) and not length and
             (not pulses or (operation in (CONFIG, SIGNAL, EM4305_READ, EM4305_WRITE) and stage != STARTING)) and
             (not cleanup or stage == STOPPING) and (not error or stage in (STOPPING, FAILED)) and
             (stage != FAILED or error) and count <= PAGE_SIZE and more <= 1,
             "Mismatched RFID ticket or stage")
    listing = operation in LISTINGS
    paths = operation in (SEARCH, FAVORITES)
    _require((not mask or (stage == DONE and listing)) and
             (not (count or more) or (stage == DONE and (listing or paths))))
    output = _field_sample(request, reader, stage) if operation == FIELD else ""
    if stage == MEASURING and operation in (SIGNAL, CONFIG, EM4305_READ, EM4305_WRITE):
        mode = request.argument.upper() if operation == SIGNAL else "EM4305"
        output = f"{mode}  {pulses} pulses"
    if operation in (FIELD, SIGNAL, LAYOUT, CONFIG, FILE_INFO, RAW_ANALYZE, EM4305_READ, EM4305_WRITE):
        report = reader.text(REPORT_MAX, report=True)
        _require(bool(report.strip()) == (stage == DONE) and (stage == DONE or not report))
        if report:
            if operation in (FILE_INFO, RAW_ANALYZE):
                output = _join(request.folder, request.name) + "\n" + report
            else:
                output = _diagnostic(request, report, pulses)
    elif stage == DONE:
        if listing:
            output = _listing(request, reader, mask, count, more)
        elif paths:
            output = _paths(request, reader, count, more)
        elif operation == PREPARE:
            output = "Library ready."
        elif operation == MKDIR:
            output = "Created " + request.folder
        elif operation == MOVE:
            output = "Moved to " + _join(request.argument, request.name)
        elif operation in (RENAME, RAW_RENAME):
            output = "Renamed to " + _join(request.folder, request.argument)
        elif operation in (DELETE, RAW_DELETE):
            output = "Deleted " + _join(request.folder, request.name)
        else:
            raise ValueError("Unexpected RFID operation")
    reader.finish()
    return stage, error, cleanup, output


def _response(link, opcode, payload):
    status, data = link.cmd(CATEGORY, opcode, payload)
    if status:
        raise RuntimeError(f"RFID {RESPONSES.get(status, 'invalid status')} (0x{opcode:02x})")
    return data


def _immediate(link, request):
    if request.opcode == CATALOG:
        status, data = link.cmd(CATEGORY, CATALOG, request.payload)
        if status in (3, 4):
            return _catalog(_response(link, CATALOG, b""), 1)
        if status:
            raise RuntimeError(f"RFID catalog {RESPONSES.get(status, 'invalid status')}")
        return _catalog(data, 2)
    data = _response(link, request.opcode, request.payload)
    if request.opcode == TIMER:
        return _timer(request, data)
    _require(request.opcode == SUGGEST and data.startswith(request.payload), "Invalid filename echo")
    name = data[len(request.payload):].decode()
    _require(name.isprintable())
    return _file(name, b".rfid")


def _release(link, ticket):
    deadline = time.monotonic() + RELEASE_TIMEOUT
    notified = False
    while time.monotonic() < deadline:
        pending = _response(link, STOP, ticket)
        _require(pending in (b"\0", b"\1"), "Invalid RFID stop acknowledgement")
        if pending == b"\0":
            return
        if not notified:
            print("Stopping RFID, resources still held.", file=sys.stderr, flush=True)
            notified = True
        time.sleep(POLL_INTERVAL)
    raise TimeoutError("RFID release timed out")


def _failure(request, error):
    errors = {0x101: "not enough memory", 0x102: "invalid path or file type",
              0x103: "check the microSD card", 0x104: "file or directory exceeds limits",
              0x105: "missing file, folder or page", 0x106: "unsupported name or format",
              0x108: "invalid file, index or response", 0x10D: "destination already exists"}
    if request.operation == FAVORITES:
        errors.update({0x104: "favorites full (32) or file beyond the folder scan limit (4096)",
                       0x105: "missing file, favorite or page",
                       0x10D: "favorite already at the edge"})
    if request.operation in (MOVE, RENAME, DELETE, RAW_RENAME, RAW_DELETE):
        errors[0x108] = "check the favorites index"
    if request.operation == FIELD:
        errors = {0x101: "not enough memory", 0x103: "LF frontend busy", 0x107: "measurement timed out",
                  0x10D: "LF output high, check GPIO2 and GPIO11 before retrying"}
    fallback = "check the microSD card"
    if request.operation in (FIELD, CONFIG, SIGNAL):
        fallback = "check the LF frontend"
    if request.operation == CONFIG:
        errors = {0x101: "not enough memory", 0x103: "LF frontend busy",
                  0x10D: "LF output high, check GPIO2 and GPIO11 before retrying",
                  0x107: "public query timed out", 0x108: "invalid public reply"}
    elif request.operation == LAYOUT:
        errors = {0x101: "not enough memory", 0x106: "unsupported memory plan"}
        fallback = "memory plan unavailable"
    elif request.operation == SIGNAL:
        if request.name:
            fallback += " and the microSD report destination"
        errors = {0x101: "not enough memory", 0x107: "signal analysis timed out",
                  0x106: "unsupported report name",
                  0x10D: "LF output high, check GPIO2 and GPIO11 before retrying"}
        if request.name:
            errors[REPORT_IN_USE] = f"report name already in use on microSD, choose another name for {request.name}"
    reason = errors.get(error, fallback)
    if request.operation == CONFIG:
        reason += ", protection status unknown"
    if request.operation == RAW_ANALYZE and error in (0x104, 0x106, 0x108):
        prefix = ["folder", request.folder] if request.folder else []
        reason += "\nInspect with rfid " + shlex.join(prefix + ["file_info", request.name])
    return RuntimeError(f"RFID {request.command} failed (0x{error & 0xffffffff:x}), {reason}")


def execute(link, request, *, cancelled=lambda: False):
    """One START per request. A lost acknowledgement never causes another mutation."""
    if cancelled():
        raise InterruptedError("RFID cancelled before admission")
    if request.opcode != START:
        print(_immediate(link, request))
        return
    ticket = b""
    confirmed = stop_requested = False
    try:
        status, data = link.cmd(CATEGORY, START, request.payload)
        if status in (1, 3, 4):
            confirmed = True
            raise RuntimeError(f"RFID {request.command} refused, {RESPONSES[status]}")
        _require(not status and len(data) == 4 and any(data), "RFID start unconfirmed")
        ticket = bytes(data)
        number = int.from_bytes(ticket, "little")
        print(f"RFID {request.command} admitted, ticket {number}", file=sys.stderr, flush=True)
        deadline = time.monotonic() + JOB_TIMEOUT + request.timeout_ms / 1000
        previous = None
        while True:
            expired = time.monotonic() >= deadline
            if cancelled() or expired:
                stop_requested = True
                _release(link, ticket)
            state = parse_status(request, number, _response(link, POLL, ticket))
            stage, error, cleanup, output = state
            if stage >= DONE:
                confirmed = True
                if stage == FAILED:
                    raise _failure(request, error)
                if stage == CANCELLED:
                    if expired:
                        raise TimeoutError("RFID timed out, cancellation confirmed and resources released")
                    raise InterruptedError("RFID cancelled, resources released")
                print(output)
                return
            _require(not stop_requested, "RFID still active after stop acknowledgement")
            if previous != (stage, cleanup, output):
                warning = f" (cleanup 0x{cleanup & 0xffffffff:x})" if cleanup else ""
                print((output or STAGES[stage]) + warning, file=sys.stderr, flush=True)
                previous = stage, cleanup, output
            time.sleep(POLL_INTERVAL)
    except (Exception, KeyboardInterrupt) as error:
        if not confirmed:
            print("RFID result unconfirmed.", file=sys.stderr)
            if stop_requested or isinstance(error, PermissionError):
                print("RFID release or final status unconfirmed. Disconnect before continuing.", file=sys.stderr)
            else:
                try:
                    _release(link, ticket)
                except (Exception, KeyboardInterrupt) as release_error:
                    print(f"RFID release unconfirmed ({release_error}). Disconnect before continuing.",
                          file=sys.stderr)
            if request.changes_storage:
                print("Inspect the library before retrying. The change may have completed.", file=sys.stderr)
            if not isinstance(error, (OSError, KeyboardInterrupt)):
                raise OSError(str(error)) from error
        raise
