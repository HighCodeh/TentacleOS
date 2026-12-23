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

# RFID session library

This compatibility P4 service owns up to 16 metadata records for the legacy
Companion session library. Tags last until reboot; no SD write or radio operation occurs.
The table resides in PSRAM and uses a static internal critical-section lock.
Callers receive copies, never pointers into the table. Each successful addition
gets a monotonic nonzero ID. Deletion uses that ID, so a stale row cannot delete
the tag that moved into its position. IDs are not reused during the boot.

`rfid_store_add` validates bounded, nonempty name/protocol/UID/bit-description
strings, ignores an input ID and clears unused string bytes. Full capacity or ID
exhaustion fails without changing existing records. `rfid_store_snapshot` copies
a coherent table and checks caller capacity; failed calls leave outputs alone.
`rfid_store_delete` removes only an existing ID and clears the vacated slot.

The native RFID screen and the new Companion workbench now use complete protocol
records persisted on microSD through [Service/rfid](../rfid/README.md). This
session store remains behind its existing wire IDs for older clients and the
separately labelled compatibility library. No automatic migration is attempted:
text UID/bit descriptions do not necessarily contain a complete protocol record.
See [the wire contract](../host_link/rf-commands.md).

Validation: `python3 tools/host_link/test_rfid_store.py` exercises the production
service with host mutexes under ASan/UBSan: bounds, output preservation, normalized
strings, capacity, stable IDs, stale deletion, and concurrent writers/snapshots.
Hardware field operation is outside this storage service.
