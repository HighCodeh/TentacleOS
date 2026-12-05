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

# Sub-GHz capture queue

`Service/subghz_capture` is a bounded single-producer, single-consumer queue for
copied RMT symbol blocks. It owns neither a radio nor an RMT channel or task.
The producer is one ISR; one task acquires and releases blocks. Symbol payloads
live in PSRAM, while metadata and lock-free atomic indices live in internal
memory. Depth is a power of two, at most 64 blocks; a block holds at most 4096
symbols. Allocation happens in task context and failures are logged there.

`subghz_capture_push_isr(capture, &block)` copies symbols before the DMA buffer
can be reused, then publishes count, event sequence, arm sequence and LAST.
`acquire` loans immutable storage until `release`; holding a block consumes a
queue slot. Full or malformed input latches an error without overwriting an
older block. Consumers must check the error. `reset_quiescent` and `destroy`
require stopped callbacks and no acquired block. The caller owns continuity:
new arms, LAST and missing events must never be treated as measured RF timing.

The P4 configuration has `CONFIG_RMT_RX_ISR_CACHE_SAFE=n` and
`CONFIG_RMT_RECV_FUNC_IN_IRAM=n`; the callback must run with cache available.
This PSRAM queue does not provide flash-cache-disabled acquisition guarantees.
The pinned ESP-IDF `driver/rmt_rx.h` explicitly permits `rmt_receive` in ISR
context. Its DMA EOF handler moves the channel to ENABLE before the callback,
so callers may rearm there after copying the completed symbols. Partial block
callbacks do not require rearming. Cache-disabled operation would require a
separate design and validation, not just changing a Kconfig flag.

Normal SDK RX uses a 16-block queue and an independent decoder task. Its
immutable 1024-pulse windows overlap by 512 pulses and remain queued until
`rx_poll` consumes each result with its exact RAW. There are 64 bounded window
slots. The decoder task is created once and remains idle between sessions;
its stack/TCB are firmware service storage. Session PSRAM is freed only after
RMT and any active decode have stopped. No queued window crosses a session or
retune. Startup logs one RX-armed barrier; cleanup logs queue high-water marks,
submitted/decoded/consumed window counts and maximum decode duration. These
metrics describe software work, not packet delivery or RF sensitivity. The normal
SDK worker drains the wake hint without blocking while it owns the RF lifetime
lock; its existing 10 ms retry pause happens after unlocking. This lets `rx_poll`
consume completed jobs during the wait. RMT remains armed and copied capture
continues. Saturation is still an explicit error if the consumer cannot keep up.

GUI Scan/Read retains its bounded 8192-pulse analysis and uses a separate
32-block acquisition queue with 1024-pulse overlap. RAW-to-SD keeps its existing
producer. Full behavior and limitations are documented in
[Sub-GHz](../SubGhz/README.md) and [the SDK](../app_sdk/README.md#owned-sub-ghz-sessions-abi-121).
Synchronous SDK `receive()` shares the copied partial-capture and decoder pipeline.
It waits through unknown windows until a recognized result or its 1–1000 ms
acquisition deadline. At the deadline it disables RMT, submits only delivered
pulses and allows a separate 3000 ms decoder-finalization budget. No delivered
data produces a timeout; otherwise the latest unknown is the fallback. Errors
and cancellation preserve the previous RAW. See the [bounded SDK contract](../app_sdk/README.md#bounded-sub-ghz-api-abi-113)
for cleanup and timing limits. DIAG modes 0 and 1 retain their original paths
for controlled comparisons.

Host regressions cover DMA reuse, malformed/full rings, wrap, held blocks,
slow decoding, cancellation, retune, publication after errors and physical
pulse corpus replay. A deterministic wait barrier checks that 160 ordered results
can be consumed with their paired RAW; restoring the old blocking RF-lock wait
must fail that regression. These host checks do not prove ISR latency, cache-off behavior or
sustainable throughput on the device.
