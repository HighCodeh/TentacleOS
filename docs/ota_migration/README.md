<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

# Recoverable application and data migration

Network migration revision **2** can relocate application slots, NVS, assets,
PHY, coredump and OTA metadata. It preserves the existing data byte-for-byte,
including credentials and user configuration. Install the matching P4 and C5
bootloaders and applications once with the guarded **full PC flash** before
using this capability. A revision-1 bootstrap does not support data relocation.
No eFuses are changed. Future eligible packages install over Wi-Fi without a PC.

## Layout contract

A migration binds explicit source and destination partition-table hashes for
both chips. Partition identities (type, subtype, label and flags) stay the same;
exactly two OTA apps remain. Data partitions may move and grow. Additional space
is erased; this does not automatically enlarge a filesystem's logical capacity.
Shrinking NVS or assets requires file-level export/repacking and is rejected;
raw truncation would lose records or filesystem blocks. Adding/removing partitions
and encrypted/secure-boot migrations are also rejected.

The bootloader, primary table at `0x8000`, and recovery journal at
`0x12000`–`0x1FFFF` remain fixed. They are recovery anchors, not movable payloads.
OTA metadata retains two sectors but may change address. The new inactive app
is staged outside the actual running image and all original data. Destination
data must also avoid the actual fallback image. The future empty OTA slot may
move: recovery still uses the old table and original image until confirmation.

The planner finds scratch extents in unused application space that is outside
both layouts' data, the candidate image, the fallback image and recovery anchors.
Only non-erased source sectors need scratch storage; erased sectors are recorded
in a bitmap. This is lossless sparse storage, not a filesystem used-byte estimate.
NVS/PHY swaps, overlapping assets moves and growth are supported. Insufficient
scratch capacity rejects the update; it never discards the fallback to make room.
Actual capacity is checked again offline because the live filesystem can change
between preflight and reboot. An offline capacity failure returns to the old
layout without writing destination data.

## External power and private microSD backup

Installation requires valid external input power, OTG sourcing disabled, valid
ADC/voltage telemetry at most five seconds old and battery voltage >= **3700 mV**.
This is a voltage prerequisite, not a qualified battery runtime estimate. Charging
limits are unchanged. These gates are rechecked during downloads' installation,
backup and application writes. Early reboot recovery cannot use the normal battery
service; battery reserve remains necessary for a disconnected power cable.

Both binaries and destination tables are staged on microSD and verified for size,
SHA-256, chip and ELF identity. Before migration, the P4 writes both complete
flash snapshots in `/sdcard/update/recovery-XXXXXXXX/`, flushes/syncs/closes them,
then rereads each against flash. `manifest.json` with sizes/hashes is written only
after verification. Free space must cover both chips plus 1 MiB. An incomplete
directory without a manifest is not a completed backup.

Full backups contain credentials and configuration. Keep them private; never
serve them as release assets or commit them. Concurrent live writes can fail the
backup comparison and abort preparation. These SD backups are an additional
recovery copy, not the source for automatic boot recovery: the internal sparse
snapshot remains accessible even with SD removed or the FAT filesystem unavailable.
Ethernet can download a package; installation requires replacing the host adapter
with external input power.

## Offline sequence and recovery

1. Validate both maps and images, power and SD backup. Write/verify the C5
   candidate outside protected regions and arm its persistent journal.
2. The bootloader leaves the old layout active while data needs staging. The
   installed revision-2 application enters recovery at the beginning of
   `app_main`, before NVS/LittleFS mount, radio tasks or normal UI initialization.
   It snapshots data into scratch, verifies every written sector and the complete
   snapshot CRC, seals the bitmap and records **data staged**. It then restarts.
3. The bootloader verifies the candidate and installs the new table plus NEW OTA
   selection, using the recorded destination address for OTA metadata. It records
   the trial before executing the candidate.
4. Candidate early recovery verifies the immutable snapshot and copies preserved
   data to the new locations, verifying every destination sector. Only then do
   normal services initialize. Assets formatting is disabled during a migration
   trial: mount failure restarts for rollback instead of creating an empty filesystem.
   NVS initialization failures also trigger rollback rather than accepting defaults.
5. Existing local health checks confirm the firmware and recovery journal. P4
   waits for the expected C5 ELF/table, VALID state and confirmed journal before
   performing its own migration. During C5 recovery, the P4 holds the SPI
   maintenance lease so the bridge supervisor does not reset it as an idle failure.

A prepared but unarmed transaction restores the old table. Staging interruptions
can repeat because no destination data has been changed. An interrupted new-table
copy can repeat; a subsequent unconfirmed trial restores the original table and
explicit VALID fallback OTA selection. The old application's early recovery then
restores original data from scratch, including data modified by the failed
candidate. Interrupted data restoration repeats. A verified restoration marker
prevents overwriting later user changes on subsequent ordinary boots.

C5 may restart twice and take longer while moving data; the P4 waits up to five
minutes for its health confirmation. Early recovery logs its phase before normal
UI initialization; do not interpret the temporarily blank display as completion.
The pair is not atomic: a successfully migrated C5 can remain new if P4 fails.
Packages must remain compatible with protocol v2/transport 1 across this interval.
A new attempt from a mixed pair needs source hashes matching that pair.
Downloads restart from zero; persistent recovery resumes flash operations, not HTTP.

## Fixed journal format

| Address | Contents |
| --- | --- |
| `0x12000` | Old table sector |
| `0x13000`–`0x14FFF` | Explicit VALID fallback OTA selection |
| `0x15000` | New table sector |
| `0x16000`–`0x17FFF` | NEW candidate OTA selection |
| `0x18000` | Revision-2 descriptor, old/new OTA addresses, snapshot/plan CRCs |
| `0x19000` | Armed stamp |
| `0x1A000` | Trial stamp |
| `0x1B000` | Confirmed stamp |
| `0x1C000` | Layout-restored stamp |
| `0x1D000` | Data moves and scratch extents |
| `0x1E000` | Sparse bitmap, plan binding and complete data CRC |
| `0x1F000` | Data-staged stamp |
| `0x1F010` | Data-applied stamp |
| `0x1F020` | Original-data-restored stamp |

The descriptor is invalidated before reusing a previous journal. Snapshot/plan
bytes are written before sealing it. All state sectors are erased before seal;
partial stamps are never accepted as confirmation. Recovery uses bounded internal
stack and explicit PSRAM workspace for data-sector buffers. No bulk fallback to
internal RAM is used. Corrupt recovery metadata or snapshot data fails closed;
this is not protection against physical flash failure or a damaged bootloader.

## Release preparation

After building both canonical targets, prepare a development migration feed with
explicit installed, revision-2 table binaries:

```sh
/usr/bin/python3 tools/ota/serve.py --port 8080 \
  --migrate-from-p4-table /private/installed-p4-partition-table.bin \
  --migrate-from-c5-table /private/installed-c5-partition-table.bin
```

The exporter uses `firmware_p4/build` and `firmware_c5/build`, requires the V2
recovery marker, checks partition checksums/identities and declares `app_only:
false`, `migration_revision: 2`, source hashes and destination table URLs/hashes.
Ordinary app-only feeds remain the default. No alternate config/partition profiles
are created. HTTP remains explicitly development-only: hashes check integrity
against the manifest, not authenticity of an untrusted server.

## Validation

```sh
python3 tools/ota/test_recovery.py
python3 tools/ota/test_relocation.py
python3 tools/ota/test_assets_migration.py
python3 tools/ota/test_migration_layout.py
python3 tools/ota/test_migration_rpc.py
python3 tools/ota/test_online.py
python3 tools/ota/test_feed.py # requires both canonical builds
```

Native tests exercise production code: sparse snapshots, overlapping and cyclic
data moves, growth, every simulated erase/write cut (including partial operations),
repeatable rollback, snapshot corruption, capacity checks, running-image protection,
RPC retries/timeouts, and memory/task failures. Host tests and builds do not certify
physical power loss, filesystem compatibility or electrical reliability. Bench
validation of both chips, both initial OTA slots, populated NVS/LittleFS, actual
power cuts and SD removal remains required before distributing migration packages.
