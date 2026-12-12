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

# NFC configuration service

`firmware_p4/components/Service/nfc_config` owns configuration operations separately
from presentation. One opaque owner starts a session, submits one field on/off,
regulator-auto, poll timing or checked diagnostic operation at a time, polls a synchronized
snapshot, and requests asynchronous stop. Another owner cannot submit or stop it.

The radio worker reserves the shared HF/LF frontend before hardware initialization
and confirms field-off before readiness. Diagnostics check identity, amplitude,
regulator and any temporary field transitions. A failed field transition enters
cleanup. Cancellation drains the current bounded driver operation, then confirms
field-off, unreserves the antenna and releases the no-sleep lease in that order.
Cleanup failures retain ownership and retry; repeated errors are deduplicated.

The 4096-byte worker stack stays internal to match existing NFC SPI/driver task
constraints; snapshots are small bounded structures and no bulk buffers are
allocated. The task and radio reservation live only for the configuration session.

Poll presets are Slow (5000 us guard), Normal (1000 us) and Fast (0 us).
Each preset clears minimum-FDT validation as the native controls previously did.
The worker snapshot includes actual guard/FDT timing, including custom timing on
entry; consumers must not assume Normal before reading the snapshot.

The native NFC Config screen now consumes this service. It creates its menu and
refresh timer before starting hardware, presents checked asynchronous results, and
registers a close hook plus idempotent deletion fallback. Back remains available
during initialization, operations and errors. Poll controls show actual timing,
including Custom, instead of assuming Normal. A new session is rejected while
the previous worker is still releasing resources.

Host Link exposes ticketed start/status/stop/submit operations through the same
service; session retirement requests cleanup and blocks conflicting NFC/RFID
commands. The embedded WebUI NFC configuration panel exposes field control,
poll timing, regulator adjustment and diagnostic values using these commands.
Closing waits for confirmed cleanup; an unacknowledged start retires the Companion
connection instead of guessing a session ticket. Browser codec/lifecycle tests
pass, including Escape during startup, unknown state after read failure and
retry after failed cleanup. Unknown state disables radio mutations; a failed
Close keeps mutation controls disabled until cleanup succeeds. Layout review,
paired build and hardware acceptance remain pending.

`tools/nfc_api/test_config_service.py` compiles the production service with driver
doubles and sanitizers. It exercises task/lease/reservation/init failures,
checked diagnostics, owner admission, cancellation, field-off retry and lease
release retry, custom timing on entry and all three poll presets. The poller now has a synchronized timing getter; its host regression
and the existing nonce exchange regression pass. These are not hardware tests.
