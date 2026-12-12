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

# EMV inspection service

`firmware_p4/components/Service/nfc_emv` owns the asynchronous read-only bank-card
workflow shared by the native screen and Companion adapter. It has no
LVGL dependency. Protocol parsing and profile serialization remain in the NFC
application library; see [NFC inspector behavior](../nfc/README.md#emv-inspector).

## Ownership and lifecycle

Start reserves an owner before creating the task. A second start is rejected
while the worker is running, including cancellation and RF/power cleanup.
Cancellation is nonblocking and only accepts the current owner. The task never
publishes a handle back to the caller, so early completion cannot resurrect an
already-finished worker. Failed task creation publishes an allocation error and
releases admission. The task stack remains internal because the workflow accesses
SD/flash-backed services; the eight bulk card profiles reside in PSRAM.

Status is a synchronized copy. Profile access copies one selected card and is
allowed only for the current owner after worker completion. Starting a new
session clears published metadata before any results become accessible. It never
returns pointers to mutable worker buffers. The native UI keeps one PSRAM display
copy and polls the service; screen teardown requests cancellation without blocking
navigation. Failure to create the UI timer prevents acquisition from starting.
Reopening during cancellation shows the pending shutdown and keeps BACK usable;
once cleanup completes, OK can start a new inspection without displaying the
cancelled session as a completed read.

The worker reserves the shared antenna before initializing RF. After any attempted
poller start, including partial failure, it confirms field shutdown before releasing
the reservation and power lease. Failed field shutdown or reservation release is
retried every 100 ms, with one warning per cleanup stage. Admission remains busy
until cleanup succeeds; leaving the screen cannot grant another session access to
an antenna that is still active. Loading a saved profile acquires no RF reservation.

A null filename starts RF inspection. A nonempty basename loads only from
`/sdcard/nfc/dumps`, without radio activity; separators, traversal and oversized
paths are rejected before reserving a session. Each acquired application retains
the existing automatic profile-save behavior. A failed save remains visible while
its data stays in memory. File reservation close errors are checked.

## Validation and remaining integration

`python3 tools/nfc_api/test_emv_service.py` extracts the production admission,
cancellation and snapshot APIs and runs them with ASan/UBSan. It covers failed
task creation, completion before start returns, overlapping owners, invalid
filenames, cancellation retention and isolated copies. These are host tests,
not RF validation. `tools/nfc_api/test_emv.py` exercises the underlying EMV parser.
`tools/nfc_api/test_emv_worker.py` executes the worker with injected RF, power
and storage outcomes, checking cancellation and cleanup after every failure,
including antenna contention and transient shutdown/release failures.
`tools/nfc_api/test_emv_view.py` exercises the production refresh callback through
pending cancellation, completion, retry readiness, successful reads and failures.
The Companion wire adapter now supplies owner-scoped status and bounded per-app
metadata/log replies. Its browser inspector supports scans and the shared file
picker, application selection, metadata cards and separate log records.
Stop keeps partial application metadata available once the service confirms RF
cleanup. Browsing those results never starts acquisition; failed or pending Stop
does not permit profile reads or a new scan. Close still drains pending requests
and clears rendered metadata.
Browser tests cover bounded parsing, start/close ordering and text-only rendering;
rendered visual acceptance and physical card validation remain pending.
`tools/host_link/test_emv.py` verifies maximum-sized responses, bounds,
allocation failure and stale-session rejection. These mocks do not validate RF.
