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

# TentacleOS — Agent Instructions

## Local integrated branch exception

This checkout includes the verified High Boy Muse integration. Read
`docs/highboy/README.md` before changing build, protocol or deployment paths.
`tools/build.sh` builds applications, bootloaders and assets with the IDF Component Manager enabled:
Both P4 and C5 use ESP-IDF v6.1. Preserve the paired protocol v2 headers and
the C5 memory policy in `sdkconfig.defaults`. Do not run older external `prepare.py` generators here.
`tools/flash.sh` selects chip and update mode interactively. Use `--mode app`
for the guarded application-only update, or `--mode full` for bootloader,
partition table, initial OTA data, application and assets from the same build.
Both modes require identity/capacity/security validation. Only full mode takes a
full backup. App mode verifies the current image, writes/verifies the inactive OTA
slot, then selects it as NEW while retaining a valid fallback selection. It requires
a matching installed rollback-enabled bootloader and partition map.
Full mode clears the new coredump region and preserves NVS/PHY only when their
locations and sizes are unchanged; a blank flash is also supported.
Use `--check` for validation without writing (full mode also takes a backup). Neither mode updates
the other chip or SD card. See the canonical Highboy deployment documentation.


## Project Overview

The device this firmware runs on is named **Highboy** or **High Boy**; both names refer to the same device.

Embedded firmware for the High Boy platform (ESP32-S3/P4/C5). Dual-firmware architecture: ESP32-C5 is the co-processor and ESP32-P4 is the master. This integrated profile builds separate applications; flashing P4 does not program C5.

## Repository skills

For implementation or review, consult the
[TentacleOS skills catalog](docs/agent_skills/README.md) and read the relevant
`SKILL.md` files under `.agents/skills/`. Select by the actual change: architecture,
native UI, runtime memory/tasks, lifecycle, power, storage, Companion parity,
testing and build. Combine them when responsibilities overlap; do not load every
skill or expand the task merely because a skill exists. Their focused procedures
complement these instructions and canonical subsystem documents.

Before adding automation, consult the catalog's
[existing tools](docs/agent_skills/README.md#existing-tools-and-their-limits),
the affected subsystem documentation and its registered runners. Reuse or extend
the existing scripts, services and test fixtures when they cover the need. A new
runner, wrapper, service or integration needs a concrete missing capability;
do not create a second workflow merely to expose an operation already available.

Clients with repository skill support may discover them automatically. Otherwise,
read the linked files directly; do not assume that metadata alone loads a skill.

## Communication and skill visibility

Use the user's language. At the start of implementation or review, name the
skills selected for the task and briefly explain what each contributes. Use the
exact skill names and link their `SKILL.md` files when useful. Read the selected
instructions before applying them; being listed as available does not mean a
skill was used. If another skill becomes relevant during the work, announce it
when first applying it. Announce each skill once per task, not before every
command, and do not load unrelated skills merely to produce an announcement.

Keep progress updates short and concrete: what was learned or changed, any
material blocker, and what the next check will establish. Explain decisions that
affect the requested result; summarize routine tool activity instead of narrating
each command. Continue authorized work without asking the user to approve the
skill selection or routine next steps.

Lead the final response with the actual result and its effect for the user.
Summarize validation with the checks performed and their outcomes; include
commands, file links or reviewed renders when they help assess the result.
Keep failures and pending work visible, with their reasons and remaining steps;
distinguish a check that passed, failed or was not run. Match detail to the size
of the change: a small task needs a brief answer, while complex work may need
more explanation. Avoid repetitive skill lists, raw log dumps and a rigid report
template for every task. These presentation rules apply across all skills.

## Build & Flash

For firmware changes, the default validation build includes the complete offline
test gate: `./tools/build.sh --test`, or `./tools/build.sh p4 --test` /
`./tools/build.sh c5 --test` when only that target is affected. Investigate and
report a failed gate; do not remove `--test` to work around it. Documentation-only
changes require the relevant documentation checks, not a firmware build.

Use only `firmware_p4/build` and `firmware_c5/build` for regular firmware builds.
Do not create per-feature or per-profile build directories or select binaries by
modification time. Reconfigure the same `build` directory when changing profiles.
Factory-security reviews remain isolated outside the checkout with output in a
`build` subdirectory, preserving the required security workflow separation.

ESP-IDF v6.1 is the pinned version. Source the environment before any build command:

```bash
. $HOME/esp/v6.1/esp-idf/export.sh   # or rely on $IDF_PATH
```

Full paired build (C5 then P4):

```bash
./tools/build.sh --test
```

Build a single target:

```bash
./tools/build.sh c5 --test
./tools/build.sh p4 --test
```

Update an installed P4 (C5 is not programmed):

```bash
./tools/flash.sh p4 -p /dev/your-p4-port
./tools/flash.sh c5 -p /dev/your-c5-port
```

## Formatting

Formatting is handled automatically by the `.clang-format` pre-commit hook — as an agent, do **not** run it manually. CI verifies it, and `./tools/format.sh` exists for humans who want to run it themselves:

```bash
./tools/format.sh                            # fix all firmware sources
./tools/format.sh --check                    # verify all firmware sources
./tools/format.sh --changed <base-ref>        # fix files changed from a base
./tools/format.sh --check-changed <base-ref>  # verify changed files (CI uses this)
```

Config: `.clang-format` — LLVM base, 2-space indent, 100-column limit, pointers right-aligned, no sorted includes. Only `.c` and `.h` files under `firmware_*/` are formatted.

## Commit Messages

Whenever the user asks to commit, organize the authorized changes into coherent,
independently reviewable commits by logical purpose. This is the default for a
commit request; do not wait for a separate request to modularize the commits.
Separate unrelated fixes/features instead of collecting the whole worktree into
one commit. Keep each commit consistent: implementation, its regression tests,
required documentation and coordinated P4/C5 contract edits belong together.
Do not split mechanically by file or architecture layer, leave an intermediate
commit broken, or manufacture multiple commits for one indivisible change.

Inspect existing staged changes and stage only the intended paths/hunks for each
commit. Preserve unrelated user work. Follow any explicit grouping requested by
the user, use the message convention below, and report the resulting commits.
An instruction to document this workflow is not itself a request to commit.

Conventional Commits enforced by git hook and CI. Format: `<type>(<scope>): <description>`

Types: `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `chore`, `ci`, `build`, `revert`, `delete`, `deleted`, `remove`, `removed`, `diag`, `tweak`

Breaking changes use `!` before the colon. Header max length: 200 chars.

## Repo Structure

```
firmware_c5/          # ESP32-C5 co-processor firmware
firmware_p4/          # ESP32-P4 master firmware (embeds C5 binary)
  components/
    Drivers/          # Hardware drivers (SPI, buttons, display, radio, USB)
    Service/          # Support services (OTA, WiFi, console, storage, SPI bridge)
    Core/             # System core and main managers
    Applications/     # User-facing apps (UI, bad_usb, SubGhz, gameboy, nfc)
    Drivers/spi_bridge_phy/  # SPI bridge physical layer (P4 side)
  main/main.c         # Entry point
common/metadata/      # Shared metadata
tools/                # Build, flash, format, setup scripts
```

Each target is a standalone ESP-IDF project with its own `CMakeLists.txt`, `partitions.csv`, and `sdkconfig.defaults`.

**Component placement:** every firmware component lives under one of the four
architecture roots — `Applications/`, `Core/`, `Drivers/`, `Service/`. Do **not**
add a new top-level component directly in `components/`. When a piece of code must
be its own component (to break a dependency cycle, or to override an IDF component),
nest it under the matching root and register it via `EXTRA_COMPONENT_DIRS` in the
project `CMakeLists.txt`. Existing examples: `Applications/gameboy`,
`Applications/doom`, `Core/resource_mgr`. The FatFS override is generated beneath
`<build>/components/Service/fatfs`; its tracked patch metadata remains in
`firmware_p4/components/Service/fatfs`.

## Subsystem boundaries and lifecycle review

- Keep peripheral access in `Drivers/`, acquisition/calibration and reusable
  background workflows in `Service/`, and presentation/input in
  `Applications/ui/screens/<feature>/`. Do not place a sensor service or its
  mathematics inside a screen directory merely because one screen consumes it.
  Acquisition/calibration services must not depend on UI/LVGL headers. Use
  synchronized snapshots or messages; dedicated rendering adapters remain separate.
- A screen owning a worker, peripheral, timer or power lease must register its
  stop hook in `screen_close_fn()`. Deletion callbacks are an idempotent fallback,
  not a replacement for releasing ownership before navigation. Check Back,
  programmatic navigation, repeated entry/exit and partial initialization failure.
- Check task/timer/buffer creation. Start dependent hardware only after required
  UI resources exist, or unwind acquired resources on failure. Keep BACK usable
  on error screens; never retain a power lease solely because initialization failed.
- Use `ui_metrics` and chrome/content bounds for layout. Verify both 240x320 and
  320x240, including raw-data/error states. Fixed render buffers may have a bounded
  size, but must not dictate off-screen label positions or unscaled projection.
- Every screen and shared UI component must follow the selected theme. Use
  `current_theme` and theme APIs for backgrounds, text, borders, selections and
  accents instead of hardcoded palette colors. Apply theme changes to existing
  screens/components or rebuild them through the supported UI lifecycle; do not
  leave cached styles or canvases using the previous palette. Keep any deliberate
  fixed-color policy centralized in the theme layer, not scattered across screens.
  Verify theme switching preserves contrast, especially for labels without a
  filled box, disabled controls and selected items, including themes loaded from SD.
- On file moves, update source registration, exported include directories, host
  tests and documentation links together. Reconfigure and build affected targets;
  do not rely on an old build's source glob or a successful compile alone.

## Firmware regression tests and runner registration — mandatory

Every new function in a firmware `.c` file and every new or changed firmware
behavior must have automated regression coverage in the same change. Create or
extend a runnable test for the affected subsystem; exercising a function through
its public behavior is valid and does not require one separate test file per
function. Test production code wherever possible instead of reimplementing its
logic in a fixture or only checking that source text contains a symbol.

Register every new test runner in the appropriate suite (`tools/highboy/test.command`
for host tests or `tools/highboy/test_ui.command` for native UI tests). New suites
must also be registered in `tools/highboy/test_all.command`, reached by
`./tools/build.sh --test`. An unregistered standalone test does not satisfy this
requirement. Failures must propagate as nonzero exit codes through every runner
and block firmware compilation; never silently skip required dependencies or
disable assertions to obtain a passing build.

Cover the broadest meaningful set of scenarios for the change: normal operation,
boundary values, malformed inputs, allocation and dependency failures, timeouts,
cancellation, repeated entry/exit, partial initialization, resource cleanup,
concurrent access and stale callbacks where applicable. Add a regression case
that reproduces each fixed bug. Verify observable outcomes and ownership/resource
invariants, not just successful calls. Keep cases deterministic and bounded;
document explicit mocks and avoid claims of exhaustive coverage.

Run the affected tests and verify their registration and failure propagation.
Offline runners must not access real devices, transmit RF, flash firmware or
require interactive selection. Hardware-only acceptance remains separate and
must be reported as unverified when unavailable, with the required follow-up.
At completion, identify the tests run, results and remaining coverage limitations.

## Change impact and dependent updates — mandatory

A requested change includes the updates needed to keep its consumers and
documentation consistent. Perform those updates in the same task without
waiting for a separate request to update callers, Companion or docs. Keep this
work limited to actual consequences of the change; unrelated refactors remain
out of scope. This rule applies across all repository skills.

Before changing a component's API, behavior, name, location or navigation, trace
its producers and consumers. Search symbols, paths, IDs and call sites with `rg`
and inspect the actual call chains, dispatch tables and registries; a literal
name search alone may miss indirect consumers. Identify affected interfaces,
services, client adapters, tests, assets and build registration.

Update affected declarations, callers, includes, configuration/schema consumers,
routes, menus and return destinations together. Check native UI, embedded WebUI,
BLE/USB Companion and terminal/UART commands under the parity requirements below.
Update command registration, help, completion and console examples alongside
changed service calls. A presentation rename
or menu move does not by itself justify renaming wire operations or changing
persisted IDs; preserve compatibility or provide an explicit migration when the
requested behavior requires a contract change.

Update the canonical documents under `docs/` for the changed component and its
affected consumers, including API examples, navigation maps, protocol contracts
and delivery instructions where relevant. Maintain existing sections, index
entries and in-tree pointers according to the documentation rules below. Code
and documentation must describe the same current behavior.

Before finishing, search for stale references, explain intentionally retained
compatibility aliases, and run the affected producer and consumer regressions
under the existing test/build rules. Do not update a mock alone while leaving
its production consumer stale. If a dependent client or module is unavailable,
report the exact missing access or implementation and required follow-up;
do not claim complete parity from the parts that were accessible.

## Companion feature parity — mandatory

Whenever a user-facing firmware feature is added or changed, maintain parity in
the same change across the native interface, the WebUI served by the Highboy's
embedded HTTP server, the normal Companion over BLE and USB, and terminal/UART
commands for operations that can be expressed through the console. This includes
actions, settings, results, progress, errors and cancellation where applicable.
Every feature must have a documented protocol contract and firmware handlers
usable by all supported Companion transports; a native-only implementation or
a browser-only endpoint is not sufficient.

Reuse the shared services and Host Link contracts rather than duplicating feature
logic per transport. Keep P4/C5 protocol definitions synchronized, update client
adapters and subsystem documentation, and validate ownership, disconnect cleanup
and reentry. An operation or transport that cannot be supported must expose an
explicit unsupported/busy result with its reason, not a success placeholder.
Do not claim parity based only on menu entries, mocks or a successful build.

Treat the terminal as a supported consumer of the same services. Check existing
commands before adding another adapter; expose relevant status, actions, settings,
results, errors and cancellation without duplicating business logic. Preserve
ownership and physical-confirmation requirements. Report admission separately
from completion and never replay a mutation after an uncertain result. Document
unsupported console operations with their reason, and keep console help,
completion, `docs/console/` and subsystem examples aligned. Test the actual command
handlers, malformed arguments, bounds, contention, late completion and cleanup;
register their runners in the normal test suite.

At the end of each task, explicitly list what could not be implemented, accessed
or verified, why, and what remains necessary to complete it. Distinguish missing
implementation from untested hardware behavior and unavailable client code.
If nothing remains, state that there are no outstanding limitations for the
requested scope. Do not silently omit unfinished items or redefine them as done.

## Memory placement

Prefer PSRAM for buffers, tables and other bulk data whenever the access context
and hardware permit it. Use explicit PSRAM allocation capabilities and check
failures before starting dependent workers or peripherals. Keep internal RAM for
objects that require it, including cache-disabled/ISR paths, synchronization
primitives, task control blocks and hardware-specific DMA constraints. Verify the
actual peripheral/SDK requirements; DMA support in PSRAM is target-dependent.
Do not silently fall back to internal RAM for bulk allocations merely to hide a
PSRAM failure. Document justified exceptions and bounded storage lifetimes.
Preserve the C5 memory policy and CI RAM budgets; validate linker reservations
separately from runtime heap/stack measurements on hardware.

## Third-party dependencies

Use the IDF Component Manager for third-party libraries. Declare dependencies
in the consuming component's `idf_component.yml` (the existing project manifests
are `firmware_p4/main/idf_component.yml` and `firmware_c5/main/idf_component.yml`).
Use explicit compatible version constraints; for Git sources, pin a revision.
Let the manager populate `managed_components/`. Do not edit generated dependency
sources or add copies to `vendor/` merely to avoid dependency resolution.

The normal build enables the manager with `IDF_COMPONENT_MANAGER=1`.
This is a build environment setting, not a `sdkconfig.defaults` option.

A local override is an exception requiring a concrete technical reason, such
as necessary source changes unavailable upstream. Document its origin/revision,
license, local changes and update procedure in the subsystem documentation.
Keep it under the appropriate architecture root and register it explicitly in
CMake. The Lua and MicroQuickJS integrations live under `Service/script_engine`;
their restricted build and local adaptation are documented in `docs/scripts/README.md`.

The P4 `components/Service/fatfs` directory is one such exception: it contains a
reviewed patch and hash manifest for the SDK v6.1 FatFS component. During CMake
configuration, `tools/fatfs/prepare.py` generates the exFAT override beneath the
selected build directory without modifying the SDK or downloading sources.
Never edit the generated copy. Read `docs/fatfs/README.md` before changing this
integration; retain upstream notices and the source/patch verification gates.
The NFC legacy DES primitive is another scoped exception: IDF 6.1 removed it,
but NFC card protocols require it. Its upstream origin and isolated adaptation
are documented under `Applications/nfc/protocols/common/legacy_des`.

## Documentation

Project documentation lives in `docs/` — one directory per component, indexed in
[docs/README.md](./docs/README.md). When you need to understand a subsystem, a
decision, or the project, consult its `docs/<component>/README.md` first (each
component's in-tree README points back to it) instead of guessing from the code.
Always keep it up to date: when you change a subsystem's behavior, contract, or
interface, update its doc in the same change.

### Documentation organization checks

- Maintain one canonical component document and an in-tree README pointer. Use
  the component's name for driver documentation (for example `docs/qmi8658a/`);
  document the service separately and link UI controls/lifecycle from `docs/ui/`.
- Add new components to the existing index table, not an unrelated trailing list.
- Update behavior in its existing subsystem section. Do not append a sequence of
  commit summaries as a substitute for maintaining the current contract. Keep
  historical validation explicitly labeled and distinguish host mocks from tests
  on hardware. Update capability comparisons when their stated scope changes.
- Check moved/new relative links and required assets. Document which deployment
  installs an asset; an app-only build or flash does not prove the asset is present.

## License headers — mandatory for every file

Every first-party file you create or modify MUST carry the project's license
notice at the top. This applies to source files, headers, scripts, tests, build
files, CI workflows, configuration files and documentation, not only `.c`/`.h`.
Use the exact full notice below, including `Copyright (c) 2025 HIGH CODE LLC`.
Do not replace it with an SPDX-only header, change the year, abbreviate the text,
or copy a license from an illustrative example. Adapt only comment delimiters.

```c
// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
```

Use the format's native comments (`//`, `#`, or HTML comments in Markdown).
A required shebang or format declaration stays first; the license follows
immediately. For JSON, binaries or other formats that cannot contain comments,
place the notice in an adjacent `<filename>.license` file instead of breaking
the format. Generated artifacts must receive notices through their generator,
never through manual edits. Preserve third-party copyright/license notices and
their actual licenses; do not replace them with the project's license. Do not
alter the text of existing license documents such as `LICENSE`.

Check these notices before finishing a change. Missing license headers are a
project standards violation, including in scripts and test fixtures.

## Coding Standards

All code MUST follow the conventions defined in [CODING_STANDARDS.md](./CODING_STANDARDS.md).
Read it before writing any code. It covers naming, types, error handling, concurrency,
file organization, logging, and header structure.

Key points an agent must not miss:

- **Public functions** are prefixed with module name (`cc1101_set_frequency()`). **Static functions** drop the prefix (`process_pulse()`).
- **Variables**: local `snake_case`, static `s_` prefix, global `g_` prefix, bools `is_`/`has_`/`can_`, output params `out_`.
- **Types**: all types use `snake_case` with `_t` suffix, prefixed by the module name (`module_name_t`), with `_cb_t` for callbacks.
- **Constants**: `UPPER_SNAKE_CASE`. Every literal with domain meaning must be a named `#define` (except `0`, `1`, `NULL`, `true`, `false`).
- **Enums**: `UPPER_SNAKE_CASE` with module prefix, include `_COUNT` sentinel when iterable.
- **Fixed-width types** from `<stdint.h>` for all hardware code. Never rely on implicit `int`.
- **Error handling**: public functions return `esp_err_t` when they can fail. Every `malloc` must be checked for `NULL`, logged with `ESP_LOGE`, and handled via `goto cleanup`. Use `goto cleanup` for functions with multiple resources.
- **Logging**: every `.c` file defines `static const char *TAG = "MODULE_NAME";` at the top. Use `ESP_LOGx` macros, never `printf`.
- **User-visible event feedback**: pair INFO/success, warning and error events with
  both `ESP_LOGI/W/E` and the corresponding `led_signal_info/warning/error()` on P4.
  INFO/success defaults to purple, warning to yellow and error to red; respect
  configured signal colors/brightness. Report successful saves only after checked
  write/close or flush completion. Deduplicate/rate-limit repeated events together
  so packet-level logs do not hold the LED on. Never call blocking blink helpers
  or I2C LED operations from ISRs/radio callbacks; forward events to task context.
  User-facing operations must also expose progress/results/errors on their screen,
  rather than requiring a serial console to understand the outcome.
- **File layout order**: license, own header, C stdlib, ESP-IDF/FreeRTOS, project headers, defines, static types, static vars, forward decls, public funcs, static funcs.
- **Headers**: `#ifndef` guards, `extern "C"` blocks, include order separated by blank lines.
- **Source file layout**: `^[0-9a-z_]+\.[ch]$`, filename is a prefix for its content.
- **Comments**: only a short, pertinent WHY when it is non-obvious. No multi-line rationale dumps, no restating what the code does, no banner/dashed-line section separators.
- **Task priority and core** come from `sys_prio.h` (`Drivers/sys_prio/include`); always pin with `xTaskCreatePinnedToCore`. UI/render on core 1, radios on core 0. See Concurrency in `CODING_STANDARDS.md`.
- **`spi_protocol.h` has two hand-maintained copies** (`firmware_p4` and `firmware_c5`). Any change to one (ops, structs, version) MUST be mirrored to the other in the same commit: they are one shared contract, kept aligned by the runtime version check. Even P4-local ops are reserved in both to avoid future collisions.
- **Only change what was explicitly asked for** — include the necessary
  [dependent updates](#change-impact-and-dependent-updates--mandatory), but do
  not add unsolicited refactors or improvements.

## Hook Setup

Run once after cloning:

```bash
./tools/setup.sh
```

This sets `core.hooksPath` to `.githooks/` (pre-commit: clang-format, commit-msg: conventional commits).

## CI

GitHub Actions runs on PRs to `main`/`dev`:
1. **Format check** — `./tools/format.sh --check`
2. **Commitlint** — validates all commits in PR
3. **Build** — both targets inside `espressif/idf:v6.1` container via `./tools/build.sh`

All must pass before merge.

## Generated Files (do not edit)

- `managed_components/` — ESP-IDF component manager (gitignored)
- `sdkconfig` / `sdkconfig.old` — ESP-IDF build config (gitignored); use `sdkconfig.defaults` instead
- `dependencies.lock` — ESP-IDF component manager lockfile (gitignored)
- Build outputs in `build/` directories (gitignored)

## Versioning

Automated via semantic-release on `main`. Do not manage versions manually — commit messages determine bumps. Version is written to:
- `firmware_p4/assets/config/OTA/firmware.json`
- `firmware_c5/assets/config/OTA/firmware.json`
- `firmware_p4/components/Service/ota/include/ota_version.h`
