---
name: tentacleos-ui
description: Build or review Highboy native LVGL screens and shared UI components, including visual design, live data, input, scrolling and return paths. Use for screen layout, navigation and usability changes.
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

# TentacleOS native UI

Read the [UI contract](../../../docs/ui/README.md),
[navigation audit](../../../docs/ui/navigation-audit.md) and
[AGENTS.md](../../../AGENTS.md). Use the existing theme, chrome, metrics, controls
and screen lifecycle. Read
[visual and flow validation](references/visual-validation.md) when changing a
screen or shared component.

Find the existing screen builder and closest registered LVGL fixture before
adding layout helpers or a simulator. Extend those paths to exercise the changed
production screen; a shared-component render alone cannot validate its
navigation, state or cleanup.

## Define the experience before the widgets

Respect the requested level of design: a simple interface remains simple; a
polished interface needs deliberate hierarchy, spacing, typography and useful
states. Do not replace a requested finished interface with a debug screen.
Both levels require the same correctness, navigation and input quality.

Write a compact flow map: entry point, states, actions, destination, BACK/ESC
behavior and retained selection/filter/page/scroll. For list → details → BACK,
restore the originating list and context. Home is a destination only when the
declared flow requires it. A refresh must not restore a selection to a different
item merely because its array index was reused.

## Build the actual screen

- Lay out inside `ui_metrics` and chrome content bounds at 240×320 and 320×240.
  Reserve distinct space for icons, labels, values and actions. Handle long
  names, large/signed numbers and supported non-ASCII text deliberately.
- Use wrapping, ellipsis or selected-row scrolling according to the content.
  Keep actions and critical values readable. Hidden clipping is not a layout fix.
- Use `current_theme` and shared theme APIs. Verify theme changes on live widgets,
  canvases and cached styles; include disabled, selected and unfocused contrast.
- Every action must be reachable with the supported buttons and touch. Keep
  focus visible and stable, respect gesture ownership, and consume opening
  gestures so they do not activate the newly opened screen.
- Scroll only real content; test empty, short, growing and shrinking lists,
  final-row reachability and bounds after deletion. Selection and scroll offset
  are separate state.
- Show idle/loading/active/stopping/success/empty/error states honestly. Keep a
  usable exit or cancellation path during errors.

## Keep live information live

Battery, scan progress and changing measurements must update while the screen
stays open. Subscribe to existing events or use bounded polling at an appropriate
cadence. Permit at most the intended in-flight work; coalesce refreshes and avoid
a task per update. Preserve user edits/focus during refresh, mark stale or invalid
samples, and recover without requiring exit/reentry.

Render only in the supported LVGL context. Worker snapshots must not contain
borrowed widget pointers. Stop timers/subscriptions through `screen_close_fn()`;
guard late completions by owner/generation, including replacement at the same
address. See [lifecycle](../tentacleos-lifecycle/SKILL.md) for pending cleanup.

Finish with executable flow/layout assertions and inspected renders of the
changed production screen, following the reference. Report uncovered states and
hardware-specific limits; a successful compile is not visual validation.
