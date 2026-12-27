---
name: tentacleos-power
description: Change or review Highboy power leases, inactivity, display dimming, sleep/wake and background activity. Use when a feature can keep hardware awake or affect power-state transitions.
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

# TentacleOS power

Read the [power manager](../../../docs/power_manager/README.md) and the affected
driver/service document before changing PM state. Use existing policy and
ownership APIs; a screen must not independently invent a sleep policy.

## Balance active work and idle behavior

- List power/no-sleep leases for the operation, their acquisition point and the
  condition that proves release is safe. Include partial initialization, stop
  failure and remote ownership. Active or uncertain hardware work must retain
  its required hold.
- Separate genuine user activity from telemetry and decoration. A battery
  refresh, animation or background status query must not continually reset the
  inactivity timer.
- Pause unnecessary display work while hidden/asleep and resume through the
  supported lifecycle. Avoid replaying a backlog of missed polling ticks.
- Keep the user's saved brightness/preferences distinct from transient
  dimming/wake state. Do not persist temporary display changes.
- Preserve existing resource admission, pending-I/O, storage-flush, C5 handshake
  and wake guards. Sleep must not forcibly stop unrelated active work.
- Propagate rejected/failed power transitions with their actual reason. A
  requested state is not a measured power state; stale snapshots must not
  authorize a transition.

## Validate transitions

Start from the existing [power-policy runner](../../../tools/power_policy/test_power_policy.py)
and [sleep runner](../../../tools/power_policy/test_sleep.py), or the affected
driver's registered fixture. Extend the relevant production path instead of
creating a separate model of sleep policy. Select scenarios for the actual
change and keep their registration in the common test gate.

Exercise active → idle → sleep → wake and cancellation at intermediate stages.
Inject acquisition, flush, handshake and hardware-release failures; confirm
balanced holds, correct unwind and reentry without duplicate workers.
Coordinate with [lifecycle](../tentacleos-lifecycle/SKILL.md) and
[storage](../tentacleos-storage/SKILL.md) where those resources are involved.

For changes to clocks, PSRAM access, DMA or wake timing, require target-specific
measurement before claiming power/performance improvement. Host tests can verify
admission and ordering; they cannot prove current draw, electrical limits,
display stability or physical wake reliability. Report those separately without
changing board limits or disabling guards to make a test pass.
