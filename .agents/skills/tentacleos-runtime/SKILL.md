---
name: tentacleos-runtime
description: Implement or review TentacleOS FreeRTOS tasks, stack sizing, PSRAM/internal RAM placement, bounded buffers and concurrency. Use when changing workers, allocation or runtime resource budgets.
---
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

# TentacleOS runtime

Read [memory rules](../../../AGENTS.md),
[concurrency standards](../../../CODING_STANDARDS.md),
[task priorities](../../../docs/sys_prio/README.md) and
[system monitoring](../../../docs/sys_monitor/README.md).
For changed budgets or stack placement, use the
[measurement procedure](references/memory-stack.md).

Locate the existing worker, allocator, admission API and diagnostic source before
adding new tasks or instrumentation. Reuse their bounded snapshots and reporting;
a new monitoring loop must cover a measured gap rather than duplicate
`sys_monitor` or the existing Host Link diagnostics.

## Make a resource budget

Inventory buffers, tables, queues, task stacks/control blocks and synchronization
objects: size/maximum count, allocation capabilities, allocator, owner, lifetime
and failure path. Check size arithmetic before allocating. Bound history, input,
result retention and producer queues; define saturation and backpressure rather
than relying on available heap.

Prefer explicit PSRAM allocation for bulk data whenever the actual access context
and hardware allow it. Check failure before starting dependent work; do not
silently consume internal RAM as a fallback. Avoid large permanent reservations
for rarely opened features. Treat persistent bounded reuse as an explicit budget,
not an unexplained leak.

Keep required internal memory for synchronization, task control blocks,
cache-disabled/ISR paths and hardware-specific DMA needs. Task stacks require a
call-chain assessment, especially for flash/NVS operations. Verify capabilities,
alignment and cache behavior per target and SDK. Moving ST7789/DMA buffers to
PSRAM requires [display-driver](../../../docs/st7789/README.md) and hardware
timing validation; PSRAM capacity alone does not establish compatibility.

## Keep scheduling bounded

Use the target's `sys_prio.h` and pinned task APIs, never raw priority/core
numbers. P4 separates UI/feed work and radio/background work; C5 is single-core
and uses its own definitions. Initialize shared state before task creation and
handle creation failure without leaving resources active.

Protect shared state with suitable mutexes/atomics or copied messages; `volatile`
is not synchronization. Specify lock ordering, bounded waits and cancellation.
Do not perform filesystem, transport or peripheral waits while holding the LVGL
lock. Avoid starvation: `taskYIELD()` does not let lower-priority ready tasks run
while the yielding task remains the highest-priority runnable task.

Size stacks from actual call paths and measured minimum headroom with margin,
including error/logging paths, rather than repeatedly guessing larger values.
Do not suppress watchdogs or monitoring to hide a stall.

Reuse existing admission and health mechanisms. `sys_monitor` observes, evicts
eligible cache and can escalate to a controlled restart; it is not a general
task killer. Resource release belongs to the owner and follows
[lifecycle](../tentacleos-lifecycle/SKILL.md).
