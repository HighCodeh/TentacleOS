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

# TentacleOS contributor skills

Repository-local skills turn the project rules into focused implementation and
review workflows. [AGENTS.md](../../AGENTS.md) remains the source of shared
requirements; [CODING_STANDARDS.md](../../CODING_STANDARDS.md) and each
subsystem's document remain authoritative for their contracts. Skills link those
sources instead of maintaining another copy of the entire development manual.

## Catalog

| Skill | Use it for |
| --- | --- |
| [tentacleos-architecture](../../.agents/skills/tentacleos-architecture/SKILL.md) | Module responsibilities, component placement, small APIs and dependencies. |
| [tentacleos-ui](../../.agents/skills/tentacleos-ui/SKILL.md) | Native design, live data, input, scrolling, themes, navigation and inspected LVGL renders. |
| [tentacleos-runtime](../../.agents/skills/tentacleos-runtime/SKILL.md) | PSRAM/internal memory, bounded buffers, task priorities/cores, stack budgets and measurements. |
| [tentacleos-lifecycle](../../.agents/skills/tentacleos-lifecycle/SKILL.md) | Initialization, owner identity, cancellation, confirmed stop, retained cleanup and reentry. |
| [tentacleos-power](../../.agents/skills/tentacleos-power/SKILL.md) | Power leases, background activity, dimming and sleep/wake guards. |
| [tentacleos-storage](../../.agents/skills/tentacleos-storage/SKILL.md) | Checked save/load, interrupted writes, mount ownership and diagnostic feedback. |
| [tentacleos-companion](../../.agents/skills/tentacleos-companion/SKILL.md) | Native/WebUI/BLE/USB parity and shared P4/C5 contracts. |
| [tentacleos-testing](../../.agents/skills/tentacleos-testing/SKILL.md) | Meaningful regressions, failure injection and registration in the complete test gate. |
| [tentacleos-build](../../.agents/skills/tentacleos-build/SKILL.md) | Builds with `--test`, canonical outputs, logical commit organization and delivery impact. |

The namespace is `tentacleos-`; folder and frontmatter names match. Each skill
has a short entrypoint and `agents/openai.yaml` metadata. UI and runtime carry
focused references for visual/flow validation and memory/stack evidence.

## Use and discovery

An AI client supporting repository skills can discover `.agents/skills/` and
select relevant descriptions. Discovery and UI metadata support vary by client;
this is not a guarantee of automatic loading in every tool or an already-open
session. Start a new session or refresh the client's skill index when necessary.

Explicit invocation example:

> Use $tentacleos-ui and $tentacleos-lifecycle to implement the requested screen,
> preserve its return context and validate the real LVGL layout.

If the client does not support this syntax, ask it to read the corresponding
`SKILL.md` paths directly. No global installation is required for the files to
be available in the checkout. Metadata does not authorize commands or external
actions beyond the user's task.

Load the relevant entrypoints and only the references needed for the change.
Do not load every skill for every task. Typical combinations:

| Request | Relevant guidance |
| --- | --- |
| Simple settings screen | UI; storage if it saves; lifecycle if it owns asynchronous work. |
| Polished results list with details | UI design and flow; lifecycle for polling/cleanup. |
| Worker or buffer optimization | Runtime; lifecycle; power when holds or idle behavior change. |
| New user-facing service | Architecture; Companion; applicable runtime/lifecycle/UI skills. |
| Save failure or migration | Storage; lifecycle for pending writes; compatibility and delivery impact. |
| New C function or firmware bug fix | Testing plus the affected domain; build for firmware validation. |
| Request to commit changes | Build: group by logical purpose automatically, keeping each unit consistent and preserving unrelated work. |
| Documentation-only edit | Relevant document/skill validation; no firmware build requirement. |

Skills preserve requested design ambition and existing product scope. A simple
screen still needs readable layout, usable controls and correct navigation;
an elaborate screen must not be reduced to a debug mockup.

Every request to commit includes modular organization by default; no separate
request to split commits is necessary. Group related implementation, tests and
documentation together, including synchronized P4/C5 contracts. Separate
independent changes while keeping intermediate revisions coherent. One
indivisible change can remain one commit; creating this guidance does not itself
request a commit.

## Evidence and maintenance

For native visual work, the
[render procedure](../../.agents/skills/tentacleos-ui/references/visual-validation.md)
uses existing real-LVGL runners and explains how to extend them around the
changed production screen. It combines geometric/input assertions with actual
image inspection. It is not a generic simulator that renders every screen
automatically.

For firmware changes, use `./tools/build.sh --test` (or the affected target with
`--test`). New runners belong in the normal suites; failures must block
compilation. Standalone checks during development do not replace that final
gate. Document-only skills changes need metadata/link/license checks and
verification of any executable procedure changed.

When maintaining a skill, verify frontmatter/name consistency, YAML metadata,
relative links and the full project license. Review realistic task routing,
resource contracts and commands against current source; a schema validator
cannot establish instructional quality. When the skill-creator validator is
available, run its `quick_validate.py` for every changed skill. Do not invent a
passing validation if the tool is unavailable.

Report actual commands and results, explicit mocks, reviewed images and pending
hardware/client checks. Host tests do not measure board stack headroom, physical
DMA/display timing or current consumption. Skills reduce recurring mistakes;
they do not guarantee bug-free output.

The [implementation plan](plan.md) records the scope and verification of this
initial skills set.
