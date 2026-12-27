---
name: tentacleos-companion
description: Maintain TentacleOS feature parity across native UI, embedded WebUI, BLE/USB Companion and terminal/UART, including P4/C5 wire contracts. Use when user-facing behavior, console commands or shared protocol handlers change.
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

# TentacleOS Companion parity

Read [Host Link](../../../docs/host_link/README.md),
[protocol](../../../docs/host_link/protocol.md),
[client integration](../../../docs/host_link/app-guide.md) and the relevant
command document. Before changing build/protocol paths, read
[High Boy integration](../../../docs/highboy/README.md).

## Map the complete feature

Create a compact matrix for native UI, embedded WebUI, BLE, USB and terminal/UART: action,
settings, input validation, results, live progress, errors, cancel/stop and
cleanup. Identify the existing shared service and firmware handler for each.
A menu entry or a browser-only endpoint is not parity.

Apply the shared [dependent-update rule](../../../AGENTS.md#change-impact-and-dependent-updates--mandatory)
without waiting for a separate Companion request. A hierarchy change such as
`BadUSB > functions` to `HID > BadUSB > functions` requires checking client
catalogs, routes, breadcrumbs, Back destinations and their lifecycle tests.
Preserve existing command IDs when only presentation changes, and update the
affected native/client navigation and command documentation in `docs/`.

Use shared services and Host Link contracts rather than duplicating feature
logic per transport. The embedded UI is served by Highboy's HTTP server; a local
development website does not establish embedded asset delivery. If client code
is unavailable, identify it explicitly and distinguish implemented firmware
support from client work still missing.

After changing browser sources, package metadata or the bundler, regenerate
`companion_web/bundle/` using its pinned `node build.mjs` generator. Run the
production `verify_bundle.py` and the registered WebUI tests, including packaged
asset verification. Include generated assets and their manifest in the same
delivery as their sources. An in-memory test bundle does not update the embedded
C5 payload; verify the compiled image with `verify_bundle.py --image` when built.

Check the existing command documents and client adapters before adding a new
endpoint or polling worker. For example,
[diagnostics](../../../docs/host_link/diagnostics-commands.md) already exposes
bounded heap, boot and crash information. Reuse that contract for those fields;
document and implement genuinely missing fields through the shared service and
supported transports instead of inventing browser-only telemetry.

## Preserve the wire and lifetime

Include console/UART in the same review. Reuse shared services for command
handlers, preserve owner/ticket checks and physical confirmation, and distinguish
accepted work from completed work. Update registration, help, completion and
`docs/console/` examples; test actual handlers with invalid arguments, bounds,
busy owners, delayed completion and cleanup. Document any operation that cannot
be represented in the terminal rather than silently omitting that consumer.

- Mirror operation IDs, structures and versions in both P4/C5
  `spi_protocol.h` copies, including reserved P4-local operations.
- Specify byte order, lengths, signedness, units, capacities, capability gates,
  status transitions and compatibility with older peers. Validate malformed and
  truncated replies before publishing state.
- Keep authentication and permission enforcement on firmware handlers; clients
  consume the existing authenticated transport.
- Treat service snapshots as authoritative. Do not infer cleanup, persistence or
  hardware success from a local boolean or request acknowledgement.
- Bind pending work to connection/operation generations. Drain in-flight calls
  and retire listeners/timers on close/disconnect. Never replay a side-effecting
  command after uncertain acknowledgement or into a replacement connection.
- Expose unsupported/busy with a reason where an operation cannot be supported;
  do not substitute success or hide unfinished implementation.

Validate native and client behavior against the same contract, including sliced
buffers, limits, late responses, cancellation and reentry. Use
[lifecycle](../tentacleos-lifecycle/SKILL.md) and
[testing](../tentacleos-testing/SKILL.md) for resource and runner coverage.
Update subsystem/command documentation and state which app, assets and chips
need updating using [build](../tentacleos-build/SKILL.md).
