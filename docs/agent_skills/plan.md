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

# Repository skills implementation plan

Scope: implement the contributor skills agreed on 2026-12-20, using the
`tentacleos-` namespace. Keep AGENTS.md authoritative and link canonical subsystem
documents. This task changes contributor guidance, not firmware behavior.

- [x] Inspect existing rules, architecture, lifecycle, memory policy, build gate
  and real-LVGL host render fixtures.
- [x] Create small skills for architecture, UI, runtime memory/tasks, lifecycle,
  power, storage, Companion parity, testing and build/delivery.
- [x] Provide focused references for native visual/flow validation and stack /
  memory measurement; preserve the requested design ambition and live updates.
- [x] Connect skills through AGENTS.md and the documentation index. Keep existing
  product logging behavior outside this change.
- [x] Make logical commit organization the default whenever commits are requested,
  including coherent dependencies and preservation of unrelated work.
- [x] Validate skill metadata, license notices, relative links and practical
  task routing; execute and inspect the documented LVGL render example.
- [x] Report results and remaining limits, including what still requires
  hardware or a particular AI client's skill discovery support.

Firmware flash, push, global skill installation and unrelated refactors remain
outside this task. The subsequent user request authorizes local commits grouped
by logical purpose. The existing blocked WebUI goal is not evidence that this
separate skills task is complete; this file records the execution plan because
the goal manager does not allow a second unfinished goal in the same thread.

## Verification of the initial set — 2026-12-20

- All nine skill folders passed the skill-creator `quick_validate.py` validator.
  Additional checks passed for folder/frontmatter names, invocation metadata,
  description lengths, full license notices in 25 scoped files and 67 relative
  links/anchors in the new documentation. `git diff --check` passed.
- Manual routing review covered simple and polished UI requests, live data,
  memory/stack changes, failed cleanup/reentry, power transitions, save failures,
  Companion parity, new C-function coverage, documentation-only work and commit
  grouping for independent changes versus indivisible paired contracts. This
  is an instruction review, not a test of automatic skill selection by AI clients.
- `test_keyboard_ui.py` built real host LVGL and passed its production keyboard
  assertions. `test_ui_components.py` passed its component bounds, theme,
  orientation, scroll and repeated-deletion checks. Both used the same fresh
  temporary host build; the host compiler was AppleClang via `/usr/bin/cc`.
- Four generated `files-*.ppm` snapshots were converted losslessly to PNG and
  visually inspected: portrait/landscape with dark/light fixture palettes.
  Icons and text occupy separate regions; selected long text uses its scrolling
  mode and off-viewport rows are clipped at the list boundary. These are shared
  components, not acceptance evidence for every application screen or SD theme.
- `test_settings_navigation_ui.py` passed reachability, BACK restoration and
  retained-selection assertions in both orientations/themes.

No firmware or product logging behavior changed. Firmware builds and the full
offline firmware gate were not needed for this documentation-only task. No new
test runner was introduced; the exercised UI runners were already registered.
Hardware timing, power consumption and stack headroom were not measured. All
nine skills subsequently appeared in this Codex session's available-skills
catalog, confirming discovery here. Automatic selection and execution were not
exercised across AI clients; clients without support can read the linked files
explicitly. Those are validation limits, not unfinished skill files.
