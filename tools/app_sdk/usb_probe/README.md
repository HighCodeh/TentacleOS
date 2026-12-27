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

# Generic USB Host

See the [canonical documentation](../../../docs/usb_app_host/README.md).

ABI 1.27 appends `usb_host->diagnostics(session, buffer, capacity)` to read the
retained failure stage as bounded NUL-terminated text. Existing ABI 1.26 layouts
and calls are unchanged. USBProbe now requires 1.27 and displays this stage above
the error code; charge/boost guard failures remain enforced. The firmware logs
battery validity, ADC, voltage, boost and thermal status for power-check failures.

USBProbe requests a 1400 mA USB source ceiling, matching the existing Ethernet
startup budget, to test devices whose startup load may exceed the generic
500 mA default. This is an output current ceiling, not forced consumption or a
battery charging setting. VBAT, external VBUS, attachment and boost fault guards
remain unchanged. An improvement on RTL-SDR hardware is not yet confirmed; a
`USB power output` failure still requires the BQ25896 rejection log to distinguish
low battery, external voltage, attachment loss and boost startup failure.

Widget creation and the first theme palette application run in one `ui->batch`
before USB startup. Later palette refreshes are also batched, so rendering never
sees the default LVGL widget palette between creation and styling. This uses the
existing UI ABI and requires only replacing the app, not flashing firmware.
