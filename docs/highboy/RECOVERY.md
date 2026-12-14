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

# Private paired recovery preparation

The integrated build produces applications, not a factory/full-restoration image.
`tools/highboy/recovery.py` adds an offline preparation and verification path for
reviewing restoration of a previously backed-up matching installation. It does
not flash, reset a target, generate keys or change the existing updater.

## Inputs and output

Supply the complete P4 and C5 `flash.bin` backups captured by the guarded updater,
each with its adjacent `manifest.json`, plus an app-only candidate that passes
`verify_package.py`. Backups must cover the complete target: 16 MiB for P4 and 8 MiB for C5.
The package pins the current normal partition hashes, including `ota_recovery`;
P4 has 6 MiB app slots and C5 has 3 MiB slots. Slot 1 starts at `0x620000`
on P4 and `0x320000` on C5. Older partition maps are rejected, not migrated.
Use an IDF Python containing esptool; no tool/dependency is downloaded implicitly.

```sh
python3 tools/highboy/recovery.py prepare \
  --candidate integration/release/<candidate-directory> \
  --p4-backup /private/backups/p4/flash.bin \
  --c5-backup /private/backups/c5/flash.bin \
  --out integration/recovery_candidates/<new-review-directory>
python3 tools/highboy/recovery.py verify \
  integration/recovery_candidates/<new-review-directory>
```

The tool verifies backup capture hashes/lengths/targets, exact pinned partition
maps, chip/image checksums and appended SHA-256 digests for boot and selected
apps, valid/nonpending OTA metadata, candidate slot limits and nonblank assets.
It never treats a backup's self-declared "checked" status as sufficient evidence.
Image integrity checks do not authenticate signatures or verify device identity.

The separate `security_profiles` factory layouts remain historical 8 MiB reviews.
They do not include the normal recovery journal and are not compatible with the
current normal layout. `secure_build.py` must reject that mismatch; this host-test
repair does not authorize or implement factory-security partition migration.
The partition parser supports symbolic and numeric types/subtypes and checks the
explicit target capacity without widening the default 8 MiB factory bound.

The private output includes both complete original snapshots, their capture
metadata, the copied verified candidate and `recovery.json`. That file records
snapshot/candidate/partition/assets hashes, selected slots and per-chip app-update
offsets. A private staging directory is verified before atomic publication;
errors leave no visible partial bundle and existing output is not overwritten.
Directories use mode 0700 and files 0600. No merged image or executable flashing
script is generated, so review cannot accidentally turn into a device operation.

Full snapshots may contain Wi-Fi credentials, companion tokens and private device
identity material. Keep them local, never publish them as release artifacts and
never move one device's snapshot onto another. Repository output is restricted to
ignored `integration/recovery_candidates/`; another explicit private directory
outside the repository is also supported. This does not prohibit someone from
manually copying the files elsewhere; their custody remains part of review.

## Remaining deployment review

`deployment_approved`, `device_identity_verified`, `security_state_verified`,
`assets_filesystem_validated` and `hardware_validated` remain false. Nonblank
assets are a presence check; the filesystem and runtime asset compatibility still
need inspection. The recovered pair's actual identities/security state, boot and
rollback behavior, per-device data handling and the full-restoration procedure
must be reviewed before any write. Secured-device provisioning and a production
release remain separate from these development snapshots. This tool does not
supply a universal image for erased devices, migrate partition layouts or enable
automatic main-branch releases.

## Verification evidence

`python3 tools/highboy/test_recovery.py` uses explicit synthetic flash/image
fixtures. It exercises both layouts, private publication, capture corruption,
wrong partitions, blank assets, pending/invalid OTA state, slot-1 selection,
missing peers, symlinks, tampered plans, fabricated approval, candidate corruption
and image-validator failures. The test's image validator is a fixture.

With a built candidate and the matching IDF Python, also run:

```sh
python3 tools/highboy/test_recovery_images.py integration/release/<candidate-directory>
```

This invokes the real esptool parser on both built apps and synthetic image
containers/flash snapshots, checks corruption and rejects crossed chip IDs. The
containers are intentionally non-bootable and assets are intentionally not a
filesystem. No healthy device backup, physical boot or restoration result is
inferred from either test suite.
