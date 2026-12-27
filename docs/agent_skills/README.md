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
| [tentacleos-runtime](../../.agents/skills/tentacleos-runtime/SKILL.md) | PSRAM/internal memory, bounded buffers/work, task priorities/cores, UI/monitor/idle progress, stack budgets and measurements. |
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

The shared [change-impact rule](../../AGENTS.md#change-impact-and-dependent-updates--mandatory)
makes dependent updates part of the original task across all skills. Trace a
changed API, path, behavior or menu through its consumers; update affected
modules, Companion adapters, tests and canonical documents in `docs/` together.
No separate request to update callers or documentation is needed. Preserve
compatible IDs/contracts and report inaccessible client code explicitly;
unrelated refactoring is not part of this propagation.

Every request to commit includes modular organization by default; no separate
request to split commits is necessary. Group related implementation, tests and
documentation together, including synchronized P4/C5 contracts. Separate
independent changes while keeping intermediate revisions coherent. One
indivisible change can remain one commit; creating this guidance does not itself
request a commit.

## How the agent presents its work

The shared [communication rules](../../AGENTS.md#communication-and-skill-visibility)
apply to every skill. Skill names are announced with their purpose when first
used; progress and final responses stay proportional to the task. For example,
when a screen change needs both layout and lifecycle work:

> Vou usar **tentacleos-ui** para o layout e a navegação, e
> **tentacleos-lifecycle** para garantir o encerramento dos recursos ao sair.

This announces the intended work; the agent must read those skills before
applying them. Later updates report concrete findings and the next check. The
final response leads with the result, summarizes actual validation and identifies
remaining work. This is a common communication convention, not a tenth skill or
proof that a client loaded the instructions; discovery remains client-dependent.

Skill announcements belong in the conversation. `agents/openai.yaml` supplies
skill metadata; it does not by itself configure the client's native activity or
compaction indicator. Do not claim that indicator support was installed or
verified without testing the relevant client integration.

## Existing tools and their limits

Start with the affected canonical document in the [documentation index](../README.md)
and trace its implementation and consumers. These entrypoints already support
the development workflow; inspect and reuse them before proposing new tooling.

| Need | Existing entrypoint | What still needs checking |
| --- | --- | --- |
| Complete tests and firmware build | [tools/build.sh](../../tools/build.sh) with `--test`; [aggregate gate](../../tools/highboy/test_all.command) | The gate collects the registered suites and their logs. A pass does not establish physical hardware behavior. |
| Test dependencies and standalone fixtures | [host setup](../highboy/README.md#host-regression-tests), `./tools/setup.sh --tests`, [test environment](../../tools/highboy/test_environment.sh), [temporary workspace](../highboy/README.md#test-temporary-files) | The aggregate selects the prepared test Python automatically. Use the shared workspace helper for standalone commands; the compiler must still target the host. |
| Native layout, input and renders | [UI suite](../../tools/highboy/test_ui.command) and [visual procedure](../../.agents/skills/tentacleos-ui/references/visual-validation.md) | Extend a production-screen fixture where coverage is missing. This is not a universal screen simulator or a replacement for image inspection. |
| Structural and paired contracts | [check_contracts.py](../../tools/highboy/check_contracts.py) | It checks defined protocol, architecture-root, partition and memory rules; it does not trace every dependency or prove Companion parity. |
| Runtime evidence | [system monitor](../sys_monitor/README.md) and [Host Link diagnostics](../host_link/diagnostics-commands.md) | Reuse the existing measurements. Heap snapshots do not provide per-task stack headroom, and host tests do not measure target memory or timing. |

Extend the closest registered runner for an uncovered scenario. Add a new runner
only when a distinct fixture or subsystem warrants it, and register it in the
same gate. Existing logs, exit-status handling, transport adapters and resource
owners should remain the common path. A new wrapper or MCP is not a prerequisite
for agents to use the repository's scripts and documentation.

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
