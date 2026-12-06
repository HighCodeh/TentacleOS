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

GUI Scan/Read retains its bounded 8192-pulse analysis and uses a separate
32-block acquisition queue with 1024-pulse overlap. RAW-to-SD keeps its existing
producer. Full behavior and limitations are documented in
[Sub-GHz](../SubGhz/README.md). This integration changes the native receiver;
the existing application SDK remains compatible and does not acquire the lab's
separate app-specific RX implementation.

Host regressions cover DMA reuse, malformed/full rings, wrap, held blocks,
slow decoding, cancellation, retune and physical pulse corpus replay.
These checks do not prove ISR latency, cache-off behavior or sustainable
throughput on the device.
