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

# NFC P2P service

The shared NFC-DEP initiator sends either the native text message
`High Boy NFC P2P` or the URI `https://highboy.local/` through LLCP/SNEP.
It serves the native Share screen and the Companion adapter. Payload selection
matches the native firmware; arbitrary files and peer receive mode are not
implemented by this service. The worker uses the radio core/priority from
`sys_prio.h`, with a 6144-byte internal stack. Its bounded 256-byte NDEF buffer
and protocol state remain on that stack; it does not allocate bulk storage.

## P2P task lifecycle

P2P admission and stop use the synchronized `running` state, published before
creating the task and cleared after cleanup. No task handle is published after
creation: a worker may finish before the creator resumes. This keeps an early
initialization failure from leaving a stale handle that prevents reentry or
makes Stop wait forever. `tools/nfc_api/test_p2p_lifecycle.py` exercises the
production lifecycle functions with immediate completion, creation failure,
busy admission and cancellation followed by reentry. These are host tests;
physical NFC-DEP interoperability is a separate check.

The worker acquires its no-sleep lease and reserves the HF frontend before
initialization. Cleanup retries checked field-off, frontend unreserve and lease
release in that order, retaining `running` until all succeed. Repeated identical
cleanup errors produce one warning/LED notification. Native screen exit requests
cancellation without waiting on LVGL. The bounded-operation worker owns cleanup;
`test_p2p_cleanup.py` injects failures at each release stage and verifies ordering,
retained ownership and warning deduplication. This does not replace hardware
validation of the driver's partial-initialization cleanup behavior.
The core's field-off path releases the active antenna claim only after the
register write succeeds; the worker's separate reservation remains held until
unreserve. A failed write retains both the field-fault indication and antenna
claim. The same test checks the production field-off function with denied access,
uninitialized hardware, write failure and successful retry.

## Consumers

The native screen requests cancellation on navigation. The Companion adapter
holds its session ticket until cleanup completes and exposes synchronized status;
see [Host Link](../host_link/README.md#nfc-p2p-transfer). Never call the blocking
`nfc_p2p_service_stop()` from the LVGL or Host Link worker. Use cancellation and
observe `running` instead. A failed cleanup may retain ownership indefinitely
until the hardware becomes accessible; it must not be reported as stopped.

## Validation

Run `python3 tools/nfc_api/test_p2p_lifecycle.py`,
`python3 tools/nfc_api/test_p2p_cleanup.py`, and
`python3 tools/host_link/test_nfc_p2p.py`. Browser tests live in the embedded
Companion component. These host checks do not qualify physical NFC-DEP/LLCP
interoperability or actual power transitions.
