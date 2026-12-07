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

"""Validate development feed migration metadata without touching hardware."""
import hashlib
import struct
import tempfile
from pathlib import Path
import serve


def table(entries):
    body = b"".join(struct.pack("<HBBII16sI", *entry) for entry in entries)
    body += struct.pack("<H", 0xebeb) + b"\xff" * 14 + hashlib.md5(body).digest()
    return body.ljust(3072, b"\xff")


def rejected(source, target):
    try:
        serve.validate_migration_tables(source, target)
    except ValueError:
        return
    raise AssertionError("Invalid layout accepted")


source = (serve.ROOT / "firmware_p4/build/partition_table/partition-table.bin").read_bytes()
entries = serve.partition_entries(source)
serve.validate_migration_tables(source, source)
broken = bytearray(source)
broken[20] ^= 1
rejected(bytes(broken), source)
for label in (b"nvs", b"assets", b"ota_recovery"):
    changed = [tuple(list(e[:3]) + [e[3] + 4096] + list(e[4:]))
               if e[5].rstrip(b"\x00") == label else e for e in entries]
    rejected(source, table(changed))
rejected(source, table(entries[:-1]))
relocated = []
for entry in entries:
    item = list(entry)
    label = item[5].rstrip(b"\x00")
    if label == b"ota_1": item[4] = 0x500000
    if label == b"assets": item[3] = 0xb30000
    if label == b"coredump": item[3] = 0xf00000
    if label == b"nvs": item[3] = 0xf10000
    relocated.append(tuple(item))
serve.validate_migration_tables(source, table(relocated))
with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    sources = {chip: serve.ROOT / f"firmware_{chip}/build/partition_table/partition-table.bin"
               for chip in ("p4", "c5")}
    manifest = serve.prepare(root, sources)
    assert not manifest["app_only"] and manifest["migration_revision"] == 2
    for chip in sources:
        target = manifest["targets"][chip]
        assert target["partition_table_sha256"] == hashlib.sha256(sources[chip].read_bytes()).hexdigest()
    ordinary = serve.prepare(root / "ordinary")
    assert ordinary["app_only"]
print("PASS: feed checksum/data-layout guards and ordinary/migration export")
