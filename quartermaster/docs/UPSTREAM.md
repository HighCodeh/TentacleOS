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

# Upstream contribution preparation

This contribution is based on official `HighCodeh/TentacleOS:dev` commit
`8e530dc99e48c88372d477961d87b8b71d7eb998`. It adds a built-in Quartermaster
entry to the existing Apps carousel, using stock services, power management and
SPI v2. It does not modify the `.hb` loader or add a private radio protocol to
the stock build. The previous standalone preview is preserved for reference.

The contribution targets **HighCodeh/TentacleOS:dev** and follows
[CONTRIBUTING.md](../../CONTRIBUTING.md). Keep the pull request in draft while
physical acceptance and the remaining interface work are pending.

The current sync includes upstream's launcher, Wi-Fi region/client commands and
Companion changes. Quartermaster's private node commands moved to Wi-Fi IDs
`0x6B` and `0x6C` to avoid the new AP-client commands; install matching P4 and C5
builds. The source contract check rejects duplicate command IDs. Windows host
tests use GCC packed layouts to match the device wire ABI. The native suites are
also registered in the standard UI test gate without requiring SDL.

## Reviewer map

| Area | Source |
| --- | --- |
| Launcher and native lifecycle | `firmware_p4/components/Applications/ui/screens/quartermaster` |
| Shared renderer/artwork | `firmware_p4/components/Applications/qm_ui` |
| Capture, storage and ownership | `firmware_p4/components/Service/quartermaster`, `wardrive`, `qm_storage` |
| Portable recorder/classifier | `firmware_p4/components/Core/qm_core`, `qm_classifier` |
| Companion contract | `docs/host_link/quartermaster-commands.md`, `host_link_quartermaster.c` |
| Embedded Companion adapter | `firmware_c5/components/Applications/companion_web/src/quartermaster.mjs` |
| Regression tests and simulator | `quartermaster/tests`, `quartermaster/sim` |
| Build/test CI | `.github/workflows/quartermaster.yml` |

The callback extension preserves the ordinary stock wardrive recorder when no
sink is supplied. A sink receives copied observations and NMEA from the worker;
its own writer owns its files. Busy radios, pending stock records and allocation
failures are explicit errors. Review ownership/stop ordering as well as rendering.

The app defaults to the stock theme, offers app-specific Cardputer presets, and uses a portrait orientation lease with restoration.
The eight-selection home menu preserves capture while navigating inside the app;
leaving the app still saves/stops its owned drive. Settings → Keys adds masked
replacement and confirmed removal backed by NVS. Host Link returns presence
flags only. Completed-log uploads use a P4 reader and C5 HTTPS worker with
bounded SPI chunks, progress, explicit receipts, errors and ownership-aware
cancellation. The opt-in passive scan path preserves an existing Wi-Fi station
connection. Provider requests are fixture-tested; live-service and hardware
acceptance remain open.
The supplied animation is installed by the normal P4 assets build; app-only
updates need the asset already present. The firmware and embedded Companion use
one service; external Companion client UI remains an integration item because
that client's source is not present here. The dedicated `quartermaster` console/UART
adapter now covers drive controls, GPS, alerts/devices, logs/uploads, keys, themes,
receivers and nodes through the same dispatcher. See [CONSOLE.md](CONSOLE.md).
Console-owned work survives native view exit and Companion disconnect; only its
explicit stop/cancel controls terminate it. Physical UART acceptance remains open.

Do not mark physical-testing items complete based on host fixtures, screenshots
or CI. Quartermaster now owns receive-only LoRa and configured R820T2
SDR sessions through shared reservations/services; radio records join the active
drive writer. The native, shared Host Link and embedded Companion interfaces are
implemented; actual radio throughput and coexistence remain unverified. See [VALIDATION.md](VALIDATION.md) for evidence and the
arrival checklist. A fork, successful build or draft does not imply endorsement.

## Themes and node modes

See [themes and native nodes](THEMES-NODES.md) for the new Settings palettes,
native JCMK and Biscuit Ultra/Pro Wi-Fi node implementations, branded node menu,
shared transport contracts and acceptance checks. Biscuit follows the
Dragon-Detector plain-text manager protocol; encrypted sessions and BLE roles
are unsupported. Both manager models still require physical interoperability
testing. Node mode uses the C5 exclusively and cannot
run concurrently with the local drive or Wi-Fi upload. Theme changes and ordinary
menu navigation preserve running captures and alerts. No physical acceptance is
claimed for these additions.
