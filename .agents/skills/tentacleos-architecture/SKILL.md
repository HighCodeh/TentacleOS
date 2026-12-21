---
name: tentacleos-architecture
description: Design or review TentacleOS firmware modules, component placement, dependencies and public APIs. Use when adding or moving code across Drivers, Service, Core and Applications.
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

# TentacleOS architecture

Read [AGENTS.md](../../../AGENTS.md), [coding standards](../../../CODING_STANDARDS.md)
and the affected subsystem's document in the [index](../../../docs/README.md)
before choosing a location or API. Follow the existing contract; resolve a
documentation/source mismatch explicitly.

Use the existing [contract checker](../../../tools/highboy/check_contracts.py)
for its registered structural checks, including paired headers and component
roots. It does not analyze the complete dependency graph: inspect callers,
CMake dependencies and ownership across the changed path as well. Do not add a
second checker for a rule the existing one already enforces.

## Place responsibilities

| Root | Responsibility |
| --- | --- |
| Drivers | Peripheral transactions, chip-specific timing, register access and hardware errors. |
| Service | Reusable acquisition, calibration, processing and background workflows. |
| Core | System coordination, resource admission, scheduling and health policy. |
| Applications | Application domain workflows, presentation and user input; screens live under UI. |

Trace a representative action from input through API, worker and driver, then
back through completion to the UI. Name the owner of each state and resource.
Keep chip details behind driver interfaces and synchronized data behind service
APIs. Acquisition services must not include LVGL or reach into screen objects.

For a concrete boundary, consult [NFC architecture](../../../docs/nfc/README.md):
the ST25R3916 driver is separate from the NFC application and its UI. NFC protocol
modules legitimately exist under Applications; this example is not a mandate to
move every existing application algorithm into Service.

## Implement and review

- Search for existing APIs before adding another driver wrapper, worker, cache
  or transport-specific implementation. Keep APIs small, with explicit ownership,
  units, bounds, error and cancellation contracts.
- Separate responsibilities when they have different lifetimes or dependencies.
  Avoid both a screen containing the whole subsystem and files split solely to
  make them smaller.
- Keep components under the four roots. Review CMake dependencies, exported
  headers and cycles; do not resolve a cycle by exposing private globals.
- Apply the shared [change-impact rule](../../../AGENTS.md#change-impact-and-dependent-updates--mandatory):
  trace changed interfaces through callers and registries, then update dependent
  modules, tests and canonical `docs/` sections in the same task. A move also
  includes source registration, exported includes and documentation links.
  Include console/UART consumers, command registration, help and completion in
  this trace; commands must call the same service APIs as UI and Companion.
  Preserve third-party boundaries and generated-file rules.
- For user-facing changes, also apply
  [Companion parity](../tentacleos-companion/SKILL.md). For owned asynchronous
  resources, apply [lifecycle](../tentacleos-lifecycle/SKILL.md).

Before finishing, trace success and failure through the actual call chain,
including affected consumers; check for stale symbols, paths and API examples.
Explain the chosen boundary and any justified exception. Keep the review scoped
to the requested change; unrelated architectural cleanup is not a prerequisite.
