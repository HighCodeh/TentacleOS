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

# Memory and stack evidence

Read the affected chip's `sys_prio.h`, SDK configuration, allocator calls and
[monitor contract](../../../../docs/sys_monitor/README.md). Do not assume generic
FreeRTOS port units or that two ESP targets have identical PSRAM/DMA capability.

## Before changing an allocation or stack

Make a small table for the changed path:

| Object | Maximum bytes/count | Placement/capabilities | Owner/lifetime | Failure handling |
| --- | --- | --- | --- | --- |
| Result buffer | Derived from bounded input/result limit | Explicit PSRAM when usable | Worker until its last reader releases it | Reject start before dependent hardware |
| DMA staging | Derived from peripheral transaction limit | Driver/SDK-required region and alignment | Driver through confirmed completion | Retain on uncertain completion |
| Worker stack | Call-chain budget plus measured margin | Target/SDK-compatible region | Task lifetime | Checked task creation and unwind |

These are categories, not required new allocations. Reuse existing buffers or
workers when their contracts fit. Document peak simultaneous usage: adding two
individually small queues can still exceed internal memory during overlap.

For stacks, inspect deepest calls, automatic arrays, recursion, parser/codec
frames, formatting/logging and cleanup/error paths. Move bulk scratch data out
of the stack when its ownership permits. Use compiler stack-usage/map evidence
where available, but account for library and indirect calls it omits. Record
the units used by the task-creation and stack-watermark APIs in the pinned IDF.
Do not copy a historical 6 KiB or other stack size as a universal safe value.

A stack touching flash/NVS or a cache-disabled path must remain usable throughout
that path. A buffer's CPU access and its peripheral DMA access can impose
different requirements. Verify cache maintenance, alignment, bounce buffers and
completion ordering before relocating it, especially for ST7789/SPI display
transfers. A host heap cannot validate those properties.

## Measure the stressed lifetime

The existing [Host Link diagnostics](../../../../docs/host_link/diagnostics-commands.md)
provides heap free/minimum/largest-block fields and boot/crash reports. It does
not report each task's stack headroom. Use the target's
[system monitor](../../../../docs/sys_monitor/README.md) and supported task APIs
for stack evidence, verifying units and task identity. A historical minimum
watermark is not the current unused stack; do not infer stack safety from a heap
snapshot or add a duplicate telemetry worker to obtain existing fields.

Use existing diagnostics/monitoring and resource APIs, keeping sampling bounded.
Record internal free memory, minimum free memory, largest allocatable internal
block, PSRAM usage, task stack size/minimum headroom, queue high-water levels and
owned resource counts where available.

Compare a settled baseline with startup, maximum work, worst error/cleanup and
repeated entry/exit. Separate bounded warm caches from monotonic per-cycle loss.
Low largest-block space can matter even when total free heap looks sufficient.
Record sample period, input sizes, concurrency, iterations, target/configuration
and observed limits; do not report fabricated measurements.

Exercise realistic peak paths: maximum valid inputs, simultaneous supported
activity, error/logging bursts, slow consumers, cancellation and resource
contention. Validate margin against the actual monitor thresholds and the
subsystem's worst case; a watermark from an idle task is insufficient.

For a stall/reset, collect the existing reset/crash report before repeating the
operation. Map each long initialization/library call to its core, priority and
locks. Measure the largest interval without a blocking checkpoint, continued UI
and status updates, monitor execution and idle-task progress on each watched
core. Include close/cancel during startup, not only after READY. P4's two cores
do not prevent a core-0 worker from starving a lower-priority monitor or IDLE0.
After changing scheduling, repeat the same workload with unchanged watchdog
limits and verify persistence and output equivalence as well as responsiveness.

## Validate failure before claiming improvement

Inject each relevant allocation/task/queue/timer failure. Assert no dependent
hardware start, no silent bulk fallback to internal RAM, no double free, bounded
retry and recovery on the next permitted attempt. Exercise overflow and
backpressure at queue capacity and confirm retained cleanup under failed stop.

Host sanitizers and deterministic interleavings can validate ownership and
bounds, not target stack usage, cache timing or DMA behavior. If hardware is
unavailable, provide the proposed budget, host evidence and exact measurement
still needed. Do not lower monitor thresholds, disable watchdogs or force-delete
unrelated tasks to conceal pressure. Only claim an optimization after comparable
before/after evidence under the same workload.
