---
name: tentacleos-testing
description: Create and register robust TentacleOS regression tests for new C functions, firmware changes and bug fixes. Use for production-code fixtures, failure injection, UI flows and aggregate runner integration.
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

# TentacleOS regression testing

Read [mandatory coverage rules](../../../AGENTS.md) and
[host test setup](../../../docs/highboy/README.md#host-regression-tests).
Every new firmware C function or changed behavior needs executable coverage.
Public behavior may exercise several functions; one file per function is not
required.

Find the affected subsystem's runner in the registration files below before
creating one. Extend an existing production-code fixture for missing scenarios;
add a new runner when the behavior needs a distinct fixture, not one runner per
function. Reuse the existing test environment, dependency checks and aggregate
reporting instead of maintaining a parallel test framework.

## Test the behavior that can fail

Start from an observable contract or reproduced bug. Compile/call production
code where possible; fake only explicit SDK, hardware, time or transport
boundaries. A copied algorithm, successful mock call or regex matching a symbol
does not establish functional correctness. Keep source checks for actual
structural contracts and label them accordingly.

Choose the meaningful scenarios for the change:

| Risk | Evidence |
| --- | --- |
| Bounds/parser | Empty/min/max/over-limit, truncation, invalid fields, integer overflow and sliced buffers where relevant. |
| Acquisition | Failure at each allocation/task/timer/driver step; no dependent start after failure. |
| Lifecycle | Cancel/close at asynchronous boundaries, delayed callbacks, stop failure/retry, repeated entry and connection replacement. |
| Concurrency | Controlled interleavings, ownership contention, queue saturation, lock failure, bounded work/checkpoints and status/cancellation during startup. Verify UI, monitor and watched idle-task progress on hardware where available. |
| Persistence | Short I/O, flush/close errors, interrupted replacement and unchanged confirmed state on failure. |
| UI | Real widget input, focus, scrolling, live updates, return destination and restored context; inspected renders. |
| Console/UART | Real registered handlers, help/completion, malformed arguments, byte/numeric limits, ownership contention, admission versus completion, cancellation and nonzero error propagation. |

Assert outcomes and invariants: owner identity, resources retained/released,
ordering, no duplicate mutation, bounded memory/work and honest error state.
Use deterministic clocks/barriers instead of timing luck. Make timeouts and
iteration limits finite. Use ASan/UBSan where supported; do not suppress
assertions or sanitizer findings to get a pass. Explain gaps instead of claiming
exhaustive coverage from test count.

## Make the test part of normal development

| Test type | Registration |
| --- | --- |
| Host C/Python or subsystem runner | [tools/highboy/test.command](../../../tools/highboy/test.command) |
| Native LVGL | [tools/highboy/test_ui.command](../../../tools/highboy/test_ui.command) |
| Embedded WebUI | `firmware_c5/components/Applications/companion_web/tests/*.test.mjs`, matched by the aggregate runner |
| New suite | [tools/highboy/test_all.command](../../../tools/highboy/test_all.command) |

Run the affected runner directly and verify its path through the suite to
`./tools/build.sh --test`. A standalone unregistered test is incomplete.
Check nonzero failure propagation and required dependency handling. When changing
the runner/gate itself, exercise a deliberately failing isolated fixture and
prove later groups are collected while firmware compilation remains blocked.

Offline tests must not open real devices, transmit RF, flash or ask for port
selection. Required missing dependencies are a failure, not a silent skip.
Keep tests deterministic and their fixtures bounded and licensed.

Use the existing [workspace helper](../../../tools/highboy/test_workspace.py)
for standalone commands: `python3 tools/highboy/test_workspace.py -- COMMAND ...`.
The aggregate and shell suite entrypoints already use it. Python/Node temporary
APIs inherit its private directory under `/tmp`; shell `mktemp` calls need an
explicit `"$TMPDIR/name.XXXXXX"` template on macOS as well as Linux/WSL. Avoid
retaining compiler trees or creating another cleanup wrapper. Explicit artifact
paths remain caller-owned; use the UI helper's `--renders` for image review.
See [platform and cleanup rules](../../../docs/highboy/README.md#test-temporary-files).

For firmware delivery use [build](../tentacleos-build/SKILL.md); for native UI
use [visual validation](../tentacleos-ui/references/visual-validation.md).
Report commands, actual results, explicit mocks and unresolved hardware coverage.
