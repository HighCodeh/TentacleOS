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

# Quartermaster Highboy

Quartermaster now opens from the stock **Apps → Quartermaster** launcher. The
P4 application uses TentacleOS services and the stock C5 protocol. Read the
[canonical app guide](../docs/quartermaster/README.md) for controls, GPS wiring,
assets installation, Companion behavior and current limitations.

This branch is a hardware-unverified development candidate based on official
TentacleOS `dev` at `8e530dc99e48c88372d477961d87b8b71d7eb998`. Build the normal
`firmware_p4` / `firmware_c5` targets; `quartermaster/p4` and `quartermaster/c5`
retain the earlier standalone experiment and are not the stock app.

## Simulator

The Windows package's **Start Quartermaster Simulator.cmd** opens the stock home
menu with synthetic inputs. Arrows select a card; Enter opens it. Open Wardrive
and press Enter again to start. Escape returns Home while recording continues;
on the device, Back on Home confirms save/exit. Closing the simulator saves.
G toggles simulated GPS outside the key editor.

Settings → Keys supports WiGLE API Name/Token, WDGWars and Wardrift fields.
Use synthetic values: this simulator only keeps set/unset flags for the run.
Type or paste with Ctrl+V, use Backspace, and Ctrl+Enter saves; Escape discards.
The on-screen keyboard supports device-style arrow/OK entry too. Saved values
are masked and are never included in session exports. On hardware, Logs sends
selected completed sessions using these keys. The desktop simulator performs no
network requests: F1 selects simulated success, F2 rejected credentials, F3 rate
limit, F4 no connection and F5 an invalid service reply for the next upload.
Save a drive, start another, then browse Logs and upload the earlier session to
test navigation, progress, errors and cancellation while capture continues.
The title labels the data as simulated; it never scans computer radios.

To build on Windows:

```powershell
./quartermaster/tools/build.ps1 -Target sim -Tooling C:/path/to/simulator-dependencies
ctest --test-dir quartermaster/sim/build --output-on-failure
./quartermaster/sim/build/quartermaster_highboy_sim.exe --stock
```

Dependencies: LVGL 9.4.0 at `c016f72d4c125098287be5e83c0f1abed4706ee5`,
SDL2 2.32.10 and a compatible native C/C++ toolchain. The helper accepts explicit
compiler, CMake and Ninja paths. Linux uses system SDL2/cJSON development
packages and `cmake -S quartermaster/sim -B quartermaster/sim/build
-DQM_LVGL_DIR=/path/to/lvgl` followed by build and CTest.

`--headless --stock --home-exercise --output sessions` checks all eight home
destinations while capturing, alerts, keys, removal/cancel and save.
`--headless --upload-exercise --output sessions` checks saved-file selection,
three provider receipts and four error paths plus cancellation during capture.
`--headless --stock --exercise --output sessions` exercises drive controls and
save/cancel. `--headless --stock --demo --gps-lost --run-ms 10000` exercises
unlocated recording. `tools/check_exports.py` independently parses saved files.
`--demo --stock --view home --snapshot image.bmp --run-ms 8000` captures Home.
`--view` also accepts wardrive, devices, recon, hardware, settings, logs, radio,
stats, node, keys, key-editor and upload. `--demo` starts a drive after boot; without it, use the menu.
`--stock --radio-demo` replays LoRa and spectrum; `--stock --radio-exercise`
exercises reception, ADS-B, navigation and USB loss/retry while capture/alerts
continue. `--view lora` and `--view sdr` open receiver pages. F6 simulates USB
disconnection and F7 a LoRa failure; OK retries. These are synthetic inputs, not
USB or RF access on the computer.

| Home | Settings |
| --- | --- |
| ![Home](docs/screenshots/home.png) | ![Settings](docs/screenshots/settings.png) |

The renderer is shared with the device. Desktop input/radio replay does not
emulate the stock launcher, SPI bus, battery, GPIO or actual receiver timing.
Host lifecycle tests compile the native wrapper/service separately with mocks.

Biscuit Ultra/Pro Wi-Fi node mode is available under Node. The simulator uses
the production protocol codec with a synthetic manager: F8 starts/stops its
wardrive, F9 releases the node and F10 changes the advertised compatibility mode.
Use --biscuit-demo for a running preview or --biscuit-exercise for the complete
workflow. See [node setup and limits](docs/THEMES-NODES.md). Physical Ultra/Pro
testing remains pending; encrypted sessions and BLE node roles are unsupported.

## Development and submission

- [App architecture, hardware contract and deployment](../docs/quartermaster/README.md)
- [Host Link commands](../docs/host_link/quartermaster-commands.md)
- [Validation and arrival checklist](docs/VALIDATION.md)
- [Upstream review scope](docs/UPSTREAM.md)
- [Alert reference](docs/ALERTS.md)
- [Licenses and provenance](docs/THIRD_PARTY.md)
