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

# NFC profile inspection

`Service/nfc_profile` inspects complete SD profiles using the existing native
Classic, Plus SL3, Type 2 and NFC-V parsers. It does not start an RF listener or
claim that an arbitrary text preview is an emulatable dump. Classic also accepts
the exact raw binary format supported by the native loader.

The caller supplies a concrete protocol and a validated SD path. Inspection
holds a `vfs_sdcard` lease until the parser finishes, allocates one scratch union
in PSRAM with no internal fallback, and releases both on every exit. It returns
a small identity snapshot: protocol, UID, ATQA and SAK. Failed inspection clears
the snapshot. Matching requires the same nonempty bounded UID and normalized protocol (SLIX maps to NFC-V);
ATQA and SAK are metadata, not an alternative identity match.

This is the inspection foundation for the Companion compatible-dump catalog.
`nfc_profile_list()` scans `/sdcard/nfc/dumps` in batches of at most 16 new
entries, returning at most four compatible profiles and a continuation cursor.
Callers must continue on `has_more`, even for an empty result page. The cursor
counts directory entries, not only matches; it is not a stable identity across
directory edits. Resuming replays the prefix with cancellation checks before
inspecting the next batch. Output pages belong to the caller and should live
in PSRAM. Each batch uses one PSRAM scratch union and one SD lease. Cancellation
clears the page; I/O and allocation failures propagate rather than pretending
that the directory has no matching cards. `rejected_files` counts profiles not
accepted by the selected protocol parser, not necessarily corrupt files.

`nfc_profile_catalog` runs batches in an owned worker. The query and page are
allocated in PSRAM; the worker stack remains internal. A successful new request
replaces the same owner's prior page and issues a fresh ticket. Another owner
cannot replace it. Release requests cancellation without blocking and returns
busy until the worker has released the SD lease and temporary buffers. Completed
pages remain owned until release or replacement. The worker installs its own
cancellation callback; callers must release through this API.

The [HostLink catalog commands](../host_link/README.md#compatible-nfc-dump-catalog)
expose this lifecycle and integrate disconnect cleanup and busy checks.
The WebUI saved-card library uses this catalog for Classic, Type 2 and Plus
identities. Catalog selection releases its worker/page before opening a load
screen. Loading and emulation require separate clicks. The identity-bound load
compares the UID from the actual parsed session copy, not a preliminary file
read, and validates that the expected protocol matches the loader. An identity
mismatch never publishes an emulatable profile. Long filenames that exceed the
existing 109-byte load command limit remain visible but cannot be selected.
Native NFC-V/SLIX and Texkom saved-memory loading remains directly available.
The new catalog dialog still needs visual and physical-device acceptance. Existing native emulation
screens have not yet migrated to this service.

`python3 tools/nfc_api/test_profile_inspect.py` checks dispatch, output clearing,
UID/protocol mismatch, unavailable SD, allocation failure and balanced leases
under AddressSanitizer/UndefinedBehaviorSanitizer. It also checks multi-page
catalogs with ignored files, directories, mismatched identities, parser
rejections, I/O failures and mid-enumeration cancellation. Its loader fakes exercise the
service contract; they do not validate the file parsers or physical RF behavior.

The separate `test_flipper_file.py`, `test_plus_file.py`, `test_t2t_file.py` and
`test_v_file.py` suites also pass against real parsers, including malformed and
incomplete fixtures. The NFC-V snapshot fixture covers both read-only and
mutable emulation states and refuses a snapshot while the worker is running.
