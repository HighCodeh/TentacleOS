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

# GPS receivers

## USB GPS for Wi-Fi wardriving

**Wardrive.hb** is a signed SD application with a fixed **240 × 320 portrait**
interface. Install it at `/sdcard/apps/Wardrive.hb`; open it from Apps or
Wi-Fi → WARDRIVING GPS. Firmware ABI **1.26** adds the USB GPS survey service;
after that one firmware update, UI changes require replacing only the `.hb`.

LEFT opens Wi-Fi band settings while idle; LEFT/RIGHT/OK cycles dual band,
2.4 GHz or 5 GHz. BACK returns. OK starts/pauses/resumes. RIGHT opens details;
BACK there returns without stopping. BACK on the running dashboard saves and
stops asynchronously, displaying SAVING until USB teardown and the scan finish.
The finished session remains visible; BACK exits, OK starts another session.
Finished details explicitly say USB was released instead of retaining the last
live power/connection hint. The final dashboard reports `GPS RECORDED` and the
located-record count when positions were captured. Details retain the last valid
position observed by the app, explicitly labeled `LAST GPS POSITION`; this cache
is display-only and clears on a new session. Live fix loss is still shown as no
current fix and never reuses cached coordinates for observations.
The portrait canvas restores a complete frame every
10 refresh iterations (normally about one second), repairing native-overlay or
wake repainting while retaining delta updates between. A transient display-lock
timeout retries with a full frame; five consecutive timeouts stop the app through
normal worker cleanup. `wardview status` includes the timeout counter.
USB GPS does not claim LF or drive GPIO11/GPIO12. The previous UART receiver
remains available from the console (`wardrive start uart`), not this USB app.

The main view contains unique networks, saved observations, the four strongest APs from the latest completed scan
with numerical/color RSSI, used/visible satellites, position state and SD state.
The preview replaces all four rows together; a completed empty scan clears them.
It does not discard weaker APs from the saved observations. Duplicate BSSIDs do
not consume preview rows. Unsupported SSID glyphs use an AP/BSSID suffix instead
of question marks in the small ASCII font; the complete original SSID bytes
remain in each record's `ssid_hex` field.
Coordinate details are the **receiver position**, not an inferred AP location.
The UI never shows a position unless a fresh matching RMC/GGA fix is valid.

Build `tools/app_sdk/wardrive/build.sh` in the RISC-V toolchain environment.
The shared Inter font retains its OFL license under `tools/app_sdk/nrfview`.
App capabilities are RADIO_RX, USB_HOST, FS_WRITE and UI, plus CONSOLE for
`wardview status`/`wardview frame` diagnostics. The app receives copied status;
all USB callbacks and SD buffers remain firmware-owned. Forced exit drains the
worker and USB transfers before releasing ownership. The appended API preserves
all earlier ABI entries.

Start the session while connected to the computer, then replace that cable with
the GPS receiver. The screen distinguishes waiting for USB, connected without
NMEA, searching satellites and a valid fix. Satellites are shown as used/visible;
RSSI colors accompany numerical readings. A clear view of the sky is needed for
position acquisition. Starting a session does not upload data.

The implemented receiver is the physically inspected **1546:01a7 u-blox 7**:
CDC-ACM control interface 0, data interface 1, bulk IN 0x82/OUT 0x01, 64-byte
packets. Its USB descriptor requests 100 mA. The driver receives NMEA without
changing receiver configuration, UART speed or flash. Other USB-UART chipsets
(CH340, CP210x, PL2303) are not claimed by this driver.

The host supplies an explicit accepting enumeration callback. This build enables
`CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK` for USB Ethernet; the resolved
USB stack cancels enumeration when that option is enabled and a host driver
leaves its callback NULL. Enumeration is allowed for attached devices, while
the CDC discovery callback only opens the supported u-blox VID/PID. This does
not disable Ethernet's configuration-selection callback or change GPS settings.

USB startup waits for external VBUS removal and Type-C sink attachment before
enabling 5 V. A transient Type-C status timeout is retried for at most 500 ms;
it never authorizes turning on 5 V. An already validated connection keeps its
existing power during this bounded retry, with battery/fault checks still active.
A persistent timeout or invalid controller state shuts down the GPS and records
the failing stage. This low-load GPS policy starts at **3400 mV**, stops below
**3350 mV**, and caps boost current at **500 mA** (the IC minimum selectable
limit, not measured receiver consumption). It uses fresh gauge electrical
voltage if available because the charger ADC may not convert below SYS_MIN on
battery. Existing fault, recovery and external-VBUS checks remain active.
The ordinary USB Host policy remains 3500 mV. Cutoff is latched for this session;
restart requires a new user start after charging. Hardware operation at the
thresholds requires a load/battery bench test.

Each passive Wi-Fi observation is saved in `/sdcard/wardriving/*.jsonl` with
`gps_source: "usb"` or `"uart"`. Position belongs to the receiver at the scan
midpoint, not the access point. RMC and GGA must match the epoch and coordinates,
be recent, have at least four used satellites and HDOP ≤10. No fix is stored as
`position: null`. Disconnect, overflow and serial errors invalidate partial NMEA
and fix history; Wi-Fi collection continues. USB replug reconnects the receiver.
The schema-1 `date_ddmmyy` field is an integer without leading zeros (for example,
`11226` means 01 December 2026). Consumers may zero-pad it to six digits for display.
Zero-padding an unquoted JSON number produces invalid JSON on days 1 through 9.
`python3 tools/highboy/tests/test_wardrive_json.py` compiles the production record
formatter and parses full records for those dates, long SSIDs and absent positions.

```text
wardrive open
wardrive start usb
wardrive status
wardrive pause
wardrive resume
wardrive stop
wardrive start uart
```

`start` without an argument retains the legacy UART behavior. Stop drains the
current Wi-Fi scan, flushes records and releases USB power/driver/mux ownership.
USB cleanup retries before releasing ownership so live callbacks never reference
freed receive buffers. Diagnostics retain the failure stage after reconnecting
to the computer. `wardrive status` also retains USB device/receiver enumeration,
CDC open and received-packet/byte counters across stop; they reset only on the
next USB GPS start. This distinguishes no enumeration from an open CDC port
without data and from invalid NMEA. Stop the survey before reconnecting the Mac
when the host session is still active, so the data mux returns to the console.
The host verifies that the board data mux stays routed to the P4 and allows
15 seconds for receiver enumeration after enabling power. If no compatible
receiver opens, it shuts down with a specific USB enumeration error. The last
powered/attached/mux state remains in the console diagnostic across cleanup.

Validation: `python3 tools/highboy/tests/test_wardrive_usb.py [NMEA_log]` runs the
production parser and USB service lifecycle with UBSan; it covers no-fix, valid
fix, stale/mismatched epochs, disconnect, replug, low voltage and partial-start
cleanup. Set `HB_SANITIZERS=address,undefined` where the ASan runtime works.
`python3 tools/highboy/tests/test_usb_gps_power.py` exercises the real charger
power path at both voltage policies and checks electrical fallback and faults.
`python3 tools/highboy/tests/test_usb_gps_enumeration.py` reproduces rejection
by a NULL callback in the resolved SDK enumerator and verifies the production
GPS callback/configuration with the filter enabled and disabled.
`python3 tools/highboy/tests/test_wardrive_preview.py [session_readback_log]`
checks strongest-first selection, duplicate BSSIDs, empty/new scans and display
names under UBSan, with optional replay of RSSI order from saved observations.
`python3 tools/highboy/tests/test_wardrive_ui.py` runs the production portrait
renderer and buttons under UBSan, including recovery after an external repaint,
failed partial redraw, settings, details, pause and asynchronous stop.

References: [u-blox 7 protocol manual](https://content.u-blox.com/sites/default/files/products/documents/u-blox7-V14_ReceiverDescriptionProtocolSpec_%28GPS.G7-SW-12001%29_Public.pdf),
[BQ25896 datasheet, boost operation and ADC range](https://www.ti.com/lit/ds/symlink/bq25896.pdf).

## External UART GPS test

The console test targets the GY-GPS6MV2 breakout's NEO-6 NMEA output. Default
UART settings are 9600 baud, 8N1, no flow control, matching the
[u-blox NEO-6 default configuration](https://content.u-blox.com/sites/default/files/products/documents/NEO-6_DataSheet_%28GPS.G6-HW-09005%29.pdf).
Previously configured modules may require a different `--baud`.

## Wiring

Use [schematic header numbering](../pins/README.md#v203-external-module-header),
not the legacy GPIO app's position table. That app still contains older board
assignments. Identify GPIO12 physically before connecting.

| GPS pin | Highboy connection |
| --- | --- |
| TX | GPIO12, J14 pin 13, through R80 (1 kOhm) |
| GND | Header GND (for example J14 pin 11) |
| RX | Leave disconnected; no module configuration is transmitted |
| VCC | Supply appropriate to the particular breakout; header pin 10 is 3.3 V, pin 18 is variable VSYS, not regulated 5 V |

The NEO-6 chip specification does not establish the input voltage/dropout of
all GY-GPS6MV2 breakout regulators. If your board requires 5 V at VCC, use a
regulated external 5 V supply with common GND; do not connect that supply to a
Highboy power rail. GPS TX logic must be 3.3 V-compatible. Do not connect GPS
TX to the header UART RX (GPIO37): CP2105 already drives it.

Keep the GPIO control app closed and do not drive GPIO12 from another app
while this diagnostic is running. UART1 must be unused; an installed driver
causes the command to fail without removing it. The diagnostic does not provide
system-wide pin arbitration for arbitrary external apps.

## Commands

```text
gps --geo
gps --info
gps --raw --timeout 10
gps --geo --baud 9600 --timeout 120
gps --help
```

`gps` alone is equivalent to `gps --geo`. Options select 1200-115200 baud and
1-120 seconds. The console command blocks until a result or timeout; it does
not create a background task. Raw mode runs until timeout. A separate stop
command cannot interrupt the blocked REPL. After completion/failure, the UART
is deleted and GPIO12 reset to its input/default state. The module's power is
not switched by software.

`--geo` accepts a newly received, checksum-valid GGA sentence with usable fix
quality and valid coordinates. It never returns a cached position. It converts
NMEA degrees/minutes to decimal degrees, including negative south/west values.
Estimated/manual/simulated positions (quality 6-8) are not reported as a GPS fix.
`--info` can succeed without a position, reporting quality 0 and satellite count.
UTC is the GGA time of day, not a date; altitude is the GGA mean-sea-level value
in meters. Other NMEA messages remain visible in raw mode but are not parsed.

A fresh cold start can take longer than the default timeout. Test outdoors with
an unobstructed antenna, and repeat the command or use `--timeout 120`.
No bytes suggests power/wiring/baud trouble. Valid GGA without a fix confirms
serial communication but not satellite reception. Raw lines are diagnostic
bytes and are not themselves a verified position.

## Validation

`python3 tools/highboy/tests/test_gps_nmea.py` compiles the production parser with
ASan/UBSan and checks checksum rejection, coordinate conversion, hemisphere,
no-fix and malformed/estimated fixes. Command tests also inject UART initialization/read errors, an occupied UART
and timeout to check cleanup and routing. Physical GPS acquisition, breakout supply
compatibility and antenna reception require testing on the device.

## Installation layout

The GPS candidate uses the [expanded P4 layout](../highboy/README.md#flash-and-storage-boundary):
3 MiB in each OTA slot, and 1,856 KiB for assets. Existing 0x2F0000-slot devices
need a backed-up serial migration of the table, OTA metadata, application and
rebuilt assets. The guarded app-only updater intentionally rejects the old map;
this command addition does not authorize writing a mismatched image. C5 is unchanged.
