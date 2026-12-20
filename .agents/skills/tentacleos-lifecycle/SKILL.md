---
name: tentacleos-lifecycle
description: Implement or debug TentacleOS asynchronous initialization, cancellation, stop, cleanup and reentry. Use for workers, timers, peripherals, DMA or remote operations that outlive a caller.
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

# TentacleOS lifecycle and ownership

Read the affected subsystem's [canonical contract](../../../docs/README.md) and
the [screen lifecycle rules](../../../AGENTS.md). Model the operation's lifetime
before editing individual stop calls.

Locate the production start/stop entrypoints, owner state, screen close hooks
and existing regression fixture first. Extend the current lifecycle contract;
adding a second cleanup worker or state manager can leave two owners competing
over the same resource. Test the real owner transitions rather than a parallel
test-only state machine.

## Establish the owner and completion contract

For each resource, record who creates it, who may use it, what confirms quiescence
and who releases it. Include callbacks, queues, DMA, handles, buffers, UI timers,
power leases and remote P4/C5 work. Define states equivalent to idle, starting,
active, stopping, stopped and failed-with-cleanup-pending using the subsystem's
existing representation.

An acknowledged stop request is not proof that a worker, peripheral or remote
session stopped. A timeout does not transfer ownership. Publish the distinction
between requested, accepted and completed in the service and user-facing state.
Report busy/cleanup-pending separately from a broken C5 link.

## Cover every exit

1. Acquire resources in dependency order, checking each operation. Unwind only
   what was acquired; include task, timer and callback-registration failures.
2. On close/cancel, reject new conflicting work, signal the owner, stop new
   production and drain admitted work. Order callback detachment, hardware stop
   and drain according to the actual driver contract; blindly reversing startup
   can still leave an in-flight callback.
3. Release buffers, handles and leases only after their users are quiescent.
   Retain the minimal owned state on failed cleanup and expose a bounded,
   explicit retry. Never retry a user mutation merely to recover cleanup.
4. Make repeated close/stop safe. Register native screen stop hooks in
   `screen_close_fn()`; DELETE handlers are a fallback. Do not block the LVGL
   thread waiting for a worker. A detached view may leave cleanup with its owner,
   while conflicting reentry remains blocked.
5. Bind callbacks/results to operation and connection generations. Late success
   or failure must not update a replacement screen, free a new owner's buffer,
   stop a new session or restart a retired operation.

Use owner-mediated cancellation instead of deleting a task while it may hold a
bus mutex or DMA buffer. See [runtime](../tentacleos-runtime/SKILL.md) and
[Companion](../tentacleos-companion/SKILL.md) for cross-core and transport limits.

## Exercise transitions

Test close before start, during each acquisition, during work, during stop and
after completion. Include duplicate start/stop, allocation failure, uncertain
start reply, delayed callback, failed teardown/retry, connection replacement and
repeated entry/exit. Assert resource counts, owner identity, ordering and absence
of additional work. Reopening after successful cleanup must work; reopening
before cleanup must give an honest busy state without claiming hardware failure.
