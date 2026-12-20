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

# Native UI visual and flow validation

Use this procedure for the changed screen/component. It validates host LVGL
behavior without repeatedly flashing a Highboy. It does not emulate peripheral
timing or prove that every screen in the firmware is correct.

## Run the existing render example

Prerequisites are in [host setup](../../../../docs/highboy/README.md#host-regression-tests):
a native host compiler, CMake, the test Python environment and the pinned LVGL
dependency in `firmware_p4/managed_components/lvgl__lvgl`. Check the compiler's
target; do not use an ESP cross compiler for host tests. On macOS, for example,
`/usr/bin/cc` and `/usr/bin/c++` are native compiler paths.

From the repository root, run this in Bash. The subshell keeps test environment
selection out of the caller's IDF environment:

```bash
(
  set -eu
  source tools/highboy/test_environment.sh
  python3 tools/highboy/ui_test_workspace.py --renders "$HOME/highboy-ui-renders" -- \
    bash -c 'set -eu
      python3 tools/highboy/tests/test_keyboard_ui.py "$1"
      python3 tools/highboy/tests/test_ui_components.py "$1"' ui-tests '{workspace}'
)
```

Use a new, explicit render destination; the helper refuses to overwrite an
existing directory. It retains images and license notices there, removes the
temporary compiler output after completion/error/interruption, and preserves
the command's failure status. The disposable build lives in `/tmp/highboy-ui.*`,
including on macOS, instead of following its per-user `TMPDIR`. Omit `--renders` when no image inspection is
needed. Do not leave standalone `mkdtemp`/`mktemp` build trees behind or rely on
OS reboot cleanup. Reuse this helper for individual fixtures; when an explicitly
retained host-build directory is necessary, report its path and ownership.
The full UI suite accepts the same `--renders NEW-DIRECTORY` option. See
[workspace lifecycle](../../../../docs/highboy/README.md#ui-test-temporary-files).

The first runner builds real LVGL and exercises the production keyboard with
explicit platform stubs. The second compiles production shared list, scroll,
button and icon components and produces four RGB PPM images:

| File | Geometry | Fixture palette |
| --- | --- | --- |
| `files-0-0.ppm` | 240×320 | Dark |
| `files-0-1.ppm` | 240×320 | Light |
| `files-1-0.ppm` | 320×240 | Dark |
| `files-1-1.ppm` | 320×240 | Light |

These are shared-component fixtures, not a render of an arbitrary application.
Use an image viewer or lossless PPM-to-PNG conversion for inspection. Never infer
that a changed screen is correct because only this example passed.

## Exercise the changed production UI

Find the closest runner in
[test_ui.command](../../../../tools/highboy/test_ui.command). Reuse its host
build and SDK/driver fakes; compile the actual changed screen/builder and shared
controls. The
[Files layout fixture](../../../../tools/highboy/tests/test_files_layout_ui.py)
illustrates production layout/selection tests; the
[shared-component fixture](../../../../tools/highboy/tests/test_ui_components.py)
illustrates snapshots and scroll assertions.
For a concrete BACK/selection regression, see the
[navigation fixture](../../../../tools/highboy/tests/test_settings_navigation_ui.py).

Extend an existing fixture when it already covers the screen. If no fixture
can exercise the changed path, add a bounded one using the same LVGL build and
register it in the UI suite. Implement only the missing platform fakes and
assertions; a new renderer or general simulation framework is not required.

Do not reproduce the layout in unrelated HTML, draw a mock image, or replace the
screen's own navigation/cleanup logic with a fake and then claim it was tested.
Identify any source extraction or stubs and the behavior they leave untested.
Do not bypass failed production initialization by directly constructing only the
widgets needed for a screenshot.

For snapshots, update layout and settle relevant LVGL timers/animations at
controlled times. `lv_snapshot_take(..., LV_COLOR_FORMAT_RGB888)` returns a draw
buffer: respect its stride/pixel format and release it with the matching LVGL
API after writing. Reuse the existing snapshot implementation rather than
assuming packed RGB or retaining a buffer across screen deletion. Preserve the
project notice in new fixtures/generators and generated artifacts.

## Cover geometry and appearance

Select representative states for the feature, including:

- Both orientations; light/dark and a representative SD theme when affected.
  Test a theme change while the screen remains open.
- Empty, one-item, multi-page and shrinking content; longest supported labels,
  maximum/signed numeric values, units, icons and supported Unicode.
- Loading, live updates, selection, disabled controls, error/retry and stopping.
  Show the final item and scroll endpoints as well as the initial viewport.

Assert content bounds, unintended object intersections, selectable/focusable
targets and visible selection. Allow intentional overlays and off-viewport list
rows; test their clipping and reachability rather than rejecting them blindly.
Ensure short/empty content cannot scroll into an unexplained blank region and
that deletion clamps both selection and scroll position.

Inspect the actual images at native scale and enlarged. Check glyph/value
overlap, clipped baselines, icon spacing, awkward wrapping, contrast, hierarchy,
crowded actions and wasted space. Automatic rectangle checks cannot establish
font readability or visual quality. A screenshot alone cannot establish that a
button is selectable or BACK is correct.

## Exercise the flow, including live data

Build a transition table for the affected path:

| Origin/state | Event | Destination/state | Retained context | Cleanup |
| --- | --- | --- | --- | --- |
| Result list | Open selected result | Details | Stable item identity, filter, page and scroll | Transfer or retain ownership explicitly |
| Details | BACK | Originating result list | Restore applicable list context | Retire detail polling |
| Active operation | Cancel/BACK | Stopping, then declared result/parent | Preserve valid partial results if supported | Await owner-confirmed quiescence |
| Error | Retry or BACK | Recoverable state or declared parent | No invented success/default save | Retry only the intended work |

Adapt this example to the real feature; do not override an existing documented
first-BACK-to-stop contract. Reopen the feature and verify it can start again
after successful cleanup.

Drive real input/event handlers for button, touch, BACK/ESC and programmatic
navigation as supported. Include repeated taps, holding/releasing input,
closing a pending operation and replacing the screen before an old callback.
Verify the destination and retained context, not just absence of a crash.

For live status, change the fake source after the first render and advance the
test clock: the open screen must update without reentry. Then simulate invalid /
stale data and recovery. Assert at most the intended pending query, no focus/draft
loss, and no later poll or widget access after closing. Inject timer/worker
creation failure and ensure the user can still exit.

Register new runners through
[testing](../../tentacleos-testing/SKILL.md). Save commands, fixtures, rendered
states, inspection findings and explicit gaps in the task evidence. Distinguish
host rendering from board font/assets availability, touch behavior, DMA timing,
stack headroom, frame rate and physical power consumption.
