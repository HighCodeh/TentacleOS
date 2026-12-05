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

# Thermal camera service

Thermal is a portrait `.hb` application backed by native USB acquisition. The
first installation requires firmware ABI 1.28; later presentation updates replace
only the signed SD application. App USB callbacks never execute from unloaded app
memory. See [Application SDK](../app_sdk/README.md) for capability/ownership gates.

The USB transport has its own [driver documentation](../usb_thermal/README.md).

## Supported device and evidence

The inspected Litus LSM164X Type-C module enumerated as a CH340 bridge
`1a86:7523`, interface 0. Its continuous binary stream was received on macOS at
**460800 baud, 8N1**, with DTR/RTS deasserted and no sensor commands transmitted.
This bridge VID/PID alone does not establish a thermal sensor's identity: the
service also requires validated image frames within five seconds of connection.
Only this inspected variant is supported. It is not a USB UVC camera driver.

The captured wire format carries a 32 by 24 array and one sensor-temperature
word. See [wire protocol and validation limits](wire_protocol.md). The host
retains raw frame words; the display service currently interprets signed
centidegrees. The scale agrees with the inspected room-temperature stream, but
negative temperatures, calibration accuracy, emissivity and the complete
measurement range have not been independently qualified. The final sensor word
is not presented as room ambient temperature. No emissivity, frame-rate, sensor
calibration or persistent device settings are written.

The source capture averaged about 6.5 validated frames per second. Interpolated
screen pixels do not increase the physical sensor's spatial resolution or create
additional measured frames.

## Lifecycle and memory

`thermal_service_start()` creates one acquisition worker on the radio core. The
worker holds a no-sleep lease, claims the shared USB PHY, waits for the Mac's
external VBUS to disappear, switches the Type-C controller to source, installs
the native host and CH340 driver, routes the data mux to P4 and waits for sink
attachment before enabling 5 V. An explicit enumeration filter is required by
the configured SDK; discovery then restricts opening to the inspected CH340
bridge. Vendor control requests configure the bridge only.

The ordinary host-power policy is preserved: 500 mA boost current limit, fresh
battery telemetry, existing startup checks and a 3500 mV operating guard. This
current limit is not a measurement of camera consumption. Type-C status timeout
is retried for at most 500 ms without newly authorizing power. Existing powered
operation keeps battery/fault checks active during that bounded retry. Persistent
Type-C errors, boost faults, stale voltage telemetry or insufficient battery
stop the session. No battery/thermal guard is bypassed.

The USB callback splits incoming data into a bounded PSRAM queue. Parsing and
snapshot publication happen in the worker, not in USB callbacks. Queue overflow
or disconnect increments a generation and discards partial frames; checksums
must pass before a new image is published. A disconnected camera invalidates
live image availability and can be reconnected. Enumeration has a 15-second
power-on deadline; a connected camera that produces no valid image for five
seconds stops with an explicit error. Snapshots expose sequence, age, FPS, byte,
drop and malformed-frame counters.

The parser, receive queue, worker stack and persistent latest-frame snapshot use
PSRAM. The snapshot mutex and queue control structures remain internal. The matrix bytes remain available diagnostically after stop, but `has_frame`
is cleared on disconnect and cleanup. An app that freezes an image owns its own
copied snapshot for display/save; stopped data is never labeled live.

`thermal_service_stop()` is asynchronous. Cleanup turns off 5 V, closes the
CH340 handle, unregisters CDC, drains devices and host callbacks, uninstalls USB,
restores the mux and Type-C role, then releases PHY and no-sleep leases. Native
ownership and buffers remain retained if teardown needs retries. `running`
becomes false only after this sequence. The app keeps its stopping screen
responsive. Forced unload requests cancellation and detaches app ownership;
callbacks and all remaining teardown data are native, so no unloaded app memory
is retained. A new camera start is rejected while native cleanup is still running.
Persistent electrical cleanup errors retain the relevant lease and show the
failing stage while the native worker retries.

CDC 2.4.0 can return `ESP_ERR_NOT_FINISHED` after invalidating its own driver
handle. The transport does not repeat uninstall against that destroyed handle;
it waits for the USB client count to reach zero before releasing native buffers
and host ownership. Because this SDK path leaves its internal allocation without
an accessible cleanup handle, the camera driver latches a restart-required error
and rejects subsequent camera starts until reboot. No managed SDK source is edited.

## Validation

`python3 tools/highboy/tests/test_thermal_parser.py` compiles the production parser
with UBSan and exercises captured frames, arbitrary chunk boundaries, insertion,
deletion, corruption, noise and reset. The macOS stream establishes the device's
wire behavior; USB power, CH340 enumeration, live rendering and repeated stop/
reconnect still require acceptance on High Boy after installation. Compilation
and host parser tests do not establish those physical outcomes.

Native interfaces:
- `Drivers/usb_thermal`: bounded stream transport and USB ownership teardown.
- `Service/thermal`: protocol parser, acquisition, power workflow and snapshots.
- `Service/app_runtime`: copied `.hb` ABI, capability gates and owner cancellation.
