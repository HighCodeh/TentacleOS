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

"""Export current builds as a local development OTA feed and serve only that directory."""
import argparse
import hashlib
import http.server
import json
from pathlib import Path
import re
import shutil
import struct
import tempfile

ROOT = Path(__file__).resolve().parents[2]
NOTICE = (ROOT / "firmware_p4/components/Service/fatfs/patch_manifest.json.license").read_text()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def partition_entries(data):
    if len(data) != 0xc00:
        raise ValueError("Partition table must be the exact 3072-byte IDF image")
    entries = []
    has_digest = False
    for offset in range(0, len(data), 32):
        magic = struct.unpack_from("<H", data, offset)[0]
        if magic == 0xebeb:
            if hashlib.md5(data[:offset]).digest() != data[offset + 16:offset + 32]:
                raise ValueError("Partition table MD5 mismatch")
            has_digest = True
            break
        if magic != 0x50aa:
            raise ValueError("Missing partition table checksum")
        entries.append(struct.unpack_from("<HBBII16sI", data, offset))
    if not has_digest:
        raise ValueError("Missing partition table checksum")
    return entries


def validate_migration_tables(source, target):
    old, new = partition_entries(source), partition_entries(target)
    if len(old) != len(new):
        raise ValueError("Migration preserves partition identities")
    for entry in new:
        matches = [e for e in old if (e[1], e[2], e[5], e[6]) ==
                   (entry[1], entry[2], entry[5], entry[6])]
        if len(matches) != 1 or entry[6] != 0:
            raise ValueError("Migration preserves partition identity and rejects encryption")
        previous = matches[0]
        if entry[1] != 0 and entry[4] < previous[4]:
            raise ValueError("Shrinking a data filesystem requires file-level repacking")
        if entry[1] == 1 and entry[2] == 0 and entry[4] != 8192:
            raise ValueError("OTA metadata must retain its two sectors")
        if entry[1] == 1 and entry[2] == 0x40 and entry != previous:
            raise ValueError("The recovery journal cannot move")
    if not any(e[1:5] == (1, 0x40, 0x12000, 0xe000) for e in old):
        raise ValueError("Install the recovery bootstrap by full flash first")
    apps = [e for e in new if e[1] == 0]
    if sorted(e[2] for e in apps) != [0x10, 0x11]:
        raise ValueError("Migration requires exactly two OTA applications")
    if len({e[5] for e in new}) != len(new):
        raise ValueError("Duplicate partition labels")
    for entry in new:
        if (not entry[4] or entry[3] < 0x9000 or entry[3] % 4096 or entry[4] % 4096 or
                (entry[1] == 0 and entry[3] % 65536)):
            raise ValueError("Unaligned partition")
    capacity = max(e[3] + e[4] for e in old)
    if any(e[3] + e[4] > capacity for e in new):
        raise ValueError("Destination exceeds the source layout capacity")
    ordered = sorted(new, key=lambda e: e[3])
    if any(a[3] + a[4] > b[3] for a, b in zip(ordered, ordered[1:])):
        raise ValueError("Overlapping partitions")


def prepare(destination, sources=None, test_version=None):
    version = test_version or (ROOT / "common/metadata/version_info.txt").read_text().strip()
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9.+-]{0,30}", version):
        raise ValueError("Invalid release version")
    manifest = dict(schema_version=1, version=version, development_only=True, app_only=True,
                    protocol_version=2, spi_transport_revision=1, targets={})
    images = {}
    tables = {}
    if sources:
        manifest["app_only"] = False
        manifest["migration_revision"] = 2
    for chip, chip_id in (("p4", 18), ("c5", 23)):
        build = ROOT / f"firmware_{chip}/build"
        data = (build / f"TentacleOS_{chip.upper()}.bin").read_bytes()
        table = (build / "partition_table/partition-table.bin").read_bytes()
        if (len(data) < 288 or data[0] != 0xE9 or
                struct.unpack_from("<H", data, 12)[0] != chip_id or
                struct.unpack_from("<I", data, 32)[0] != 0xABCD5432):
            raise ValueError(f"Invalid {chip} application image")
        elf_hash = digest((build / f"TentacleOS_{chip.upper()}.elf").read_bytes())
        if data[176:208].hex() != elf_hash:
            raise ValueError(f"{chip} ELF and binary disagree; rebuild first")
        slots = []
        for offset in range(0, len(table), 32):
            magic, kind, subtype, address, size = struct.unpack_from("<HBBII", table, offset)
            if magic == 0x50AA and kind == 0 and subtype in (0x10, 0x11):
                slots.append(size)
        if len(slots) != 2 or len(data) > min(slots):
            raise ValueError(f"{chip} image does not fit both OTA slots")
        images[chip] = data
        tables[chip] = table
        manifest["targets"][chip] = dict(url=f"/{version}/{chip}/firmware.bin", size=len(data),
            sha256=digest(data), elf_sha256=elf_hash, partition_table_sha256=digest(table))
        if sources:
            source = sources[chip].read_bytes()
            validate_migration_tables(source, table)
            if b"HIGHBOY_RECOVERY_V2\0" not in data:
                raise ValueError(f"{chip} application lacks migration recovery support")
            manifest["targets"][chip].update(
                partition_table_url=f"/{version}/{chip}/partition-table.bin",
                from_partition_table_sha256=digest(source))
    destination.mkdir(parents=True, exist_ok=True)
    final = destination / version
    payload = json.dumps(manifest, indent=2) + "\n"
    if final.exists():
        raise ValueError("Version directory exists; choose a new --root to preserve published files")
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=destination) as temporary:
        staging = Path(temporary) / version
        staging.mkdir()
        for chip, data in images.items():
            target = staging / chip / "firmware.bin"
            target.parent.mkdir()
            target.write_bytes(data)
            target.with_suffix(".bin.license").write_text(NOTICE)
            if sources:
                (target.parent / "partition-table.bin").write_bytes(tables[chip])
                (target.parent / "partition-table.bin.license").write_text(NOTICE)
        (staging / "manifest.json").write_text(payload)
        (staging / "manifest.json.license").write_text(NOTICE)
        staging.rename(final)
    latest = json.dumps(dict(version=version, manifest_url=f"/{version}/manifest.json"), indent=2)
    temporary = destination / ".latest.tmp"
    temporary.write_text(latest + "\n")
    temporary.replace(destination / "latest.json")
    (destination / "latest.json.license").write_text(NOTICE)
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--test-version", help="Override development feed version only; binaries stay unchanged")
    parser.add_argument("--migrate-from-p4-table", type=Path)
    parser.add_argument("--migrate-from-c5-table", type=Path)
    args = parser.parse_args()
    if bool(args.migrate_from_p4_table) != bool(args.migrate_from_c5_table):
        parser.error("Migration requires both explicit installed partition-table binaries")
    sources = dict(p4=args.migrate_from_p4_table, c5=args.migrate_from_c5_table) if args.migrate_from_p4_table else None
    root = args.root or Path(tempfile.mkdtemp(prefix="highboy-ota-http-"))
    if args.test_version is not None and not re.fullmatch(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", args.test_version):
        parser.error("--test-version requires major.minor.patch")
    manifest = prepare(root, sources, args.test_version)
    if args.test_version is not None:
        print("Test version override: installed firmware version will remain unchanged.", flush=True)
    print(f"Development feed: {root} | version {manifest['version']}", flush=True)
    if args.prepare_only:
        return
    from functools import partial
    handler = partial(http.server.SimpleHTTPRequestHandler, directory=str(root))
    with http.server.ThreadingHTTPServer((args.bind, args.port), handler) as server:
        print(f"HTTP port {args.port}; set <Mac LAN IP>:{args.port} on Highboy.", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
