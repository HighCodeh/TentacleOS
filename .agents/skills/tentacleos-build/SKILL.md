---
name: tentacleos-build
description: Validate and deliver TentacleOS changes with the complete firmware test gate, pinned ESP-IDF, canonical build directories and logical commit organization. Use for firmware builds, dependency setup, delivery review or requests to commit repository changes.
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

# TentacleOS build and delivery

Read [AGENTS.md](../../../AGENTS.md) and
[High Boy development](../../../docs/highboy/README.md) before changing build,
protocol or deployment paths. Check the current worktree so unrelated changes
are not included. Documentation-only work uses relevant document/skill checks;
it does not require firmware compilation.

## Use the gated build

From the repository root, source the pinned ESP-IDF v6.1 environment as documented
there, then use:

```sh
./tools/build.sh --test
# For a change affecting only one target:
./tools/build.sh p4 --test
./tools/build.sh c5 --test
```

The full command tests once, then builds C5 followed by P4. All three commands
run the same registered Host, native UI, WebUI and SDMMC gate. Shared protocol or
paired changes require both affected targets.

A failing suite blocks compilation. Investigate and report it; do not drop
`--test`, weaken assertions, remove registration or reuse an old binary as fresh
evidence. Distinguish expected diagnostics inside negative tests from their exit
status. Read the per-suite logs and final aggregate summary.

Reuse the [aggregate runner](../../../tools/highboy/test_all.command) for suite
collection, logging and failure propagation; do not introduce an alternate gate
or require agents to reproduce its suite list manually.

## Prepare dependencies without bypassing the gate

The gate selects the prepared project test Python environment automatically.
Use `./tools/setup.sh --tests` for documented test dependencies when needed;
do not replace the firmware's IDF Python environment. Confirm a native host
compiler is compiling host fixtures, especially when IDF tools are on PATH.
A RISC-V compiler/header path in a host ASan test is an environment problem to
investigate, not a reason to disable C diagnostics.

For a standalone fixture, reuse
[test_environment.sh](../../../tools/highboy/test_environment.sh) in a Bash
subshell when its dependencies require the project test environment. The
aggregate already sources it. Selecting Python does not verify the compiler
target or provision every system library; follow the host setup requirements.

Native UI tests need the pinned LVGL sources already resolved. If absent,
prepare dependencies with the documented Component Manager / IDF configuration
workflow before rerunning the gate. Do not present dependency preparation as a
passing firmware build.

## Preserve canonical outputs

Use only `firmware_c5/build` and `firmware_p4/build` for regular firmware
builds; reconfigure them when needed. Temporary host-test directories are separate.
Use the shared test workspace lifecycle for standalone Python/Node/shell tests;
the aggregate and suite entrypoints already apply it. Request UI `--renders`
with a new explicit destination when images need review. Do not retain complete
temporary LVGL builds by default or rely on the OS to remove them at reboot.
The helper creates test workspaces under `/tmp` on macOS/Linux/WSL and sets the
child temporary environment independently of macOS's inherited per-user `TMPDIR`.
Use `python3 tools/highboy/test_workspace.py -- COMMAND ...` for non-UI fixtures;
the UI helper shares its lifecycle and adds render export. Suite diagnostic logs
remain separately under `/tmp`. Windows runs this toolchain through WSL.
See [temporary-file lifecycle](../../../docs/highboy/README.md#test-temporary-files).
Keep IDF Component Manager enabled, pinned dependencies, C5 memory policy and RAM
budgets. Change defaults/manifests rather than generated sdkconfig, dependency
copies or build output. Preserve the separate factory-security workflow.

## Organize commits whenever the user requests them

A request to commit automatically includes organizing changes by logical purpose;
the user does not need to ask separately for modular commits. Apply the commit
rules in AGENTS.md, respecting any explicit user grouping.

1. Inspect the worktree and index. Identify independently reviewable changes and
   their dependencies; state the intended grouping briefly and proceed within
   the authorized scope.
2. Keep a feature/fix together with its necessary tests, documentation and paired
   P4/C5 contract edits. Separate an unrelated fix or feature. Do not partition
   mechanically by file, language or architecture layer. One indivisible change
   can correctly be one commit.
3. Order dependent commits so each intermediate revision remains consistent and
   does not require a later commit to repair broken code, links or registration.
   Use the relevant validation evidence for each unit; a final green tree alone
   does not prove that an earlier split is valid.
4. Stage explicit paths/hunks for one unit, review its staged diff and commit
   with a focused Conventional Commit message. Preserve pre-existing unrelated
   staged and unstaged work; do not use a blanket add/reset to clear the index.
5. Verify the resulting commit contents and remaining worktree, then report the
   hashes and purpose of each commit. Do not rewrite existing history or push
   merely because creating local commits was requested.

This workflow applies when commits are requested. Adding or reviewing the rule
does not itself authorize creating commits.

## Close with evidence

Review licenses, documentation links, runner registration, build exit status,
image/partition fit and relevant RAM budgets. For UI changes include inspected
renders; compilation alone establishes neither usability nor hardware behavior.

State deployment impact: which chips, client adapters, app image, filesystem
assets or SD content changed. App-only flash does not install missing assets or
update the other chip. Consult [application updates](../../../docs/highboy/APP_UPDATE.md)
for the actual deployment contract. Building does not authorize flash, commit or
push; follow the user's scope.

Report what ran, what passed/failed, what is implemented but unverified and what
remains missing with reasons. Never imply host mocks establish hardware timing,
memory headroom or power-loss behavior.
