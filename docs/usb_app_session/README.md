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

# Application USB session service

This service owns the generic USB Host workflow exposed by
[ABI 1.26](../usb_app_host/README.md). Hardware transport belongs to
`Drivers/usb_app_host`; power/role acquisition, the worker and app ownership belong
here. Presentation and class/vendor drivers belong to the `.hb`.

The owner is the native app task plus a monotonically increasing session ID.
USB device and job IDs are scoped to that session. Every public call checks its
owner. The ABI adapter checks `usb-host` capability and serializes calls with the
app manager's forced-stop gate, preventing the app from being killed while it owns
a service mutex. Session start creates the worker before acquiring hardware.

The worker takes a no-sleep lease and the existing exclusive `busb_host_claim`.
This excludes TinyUSB device functions, Ethernet, the SDR service and other host
owners. It waits for computer VBUS to disappear, selects the Type-C host role,
waits for Type-C attachment, enables guarded boost, then allows 350 ms for the
peripheral supply to settle before routing native USB and installing the host stack.
Stop remains responsive during settling; attachment loss aborts startup and turns
boost off. No USB enumeration or app transfer starts before this initial sequence.
The RTLSDR app requests a 1400 mA output limit; that does not force 1400 mA into
the dongle. The charger validates boost startup and battery/source conditions.
Power state is checked periodically. USB endpoints never become raw app pointers.

App exit, stop, startup failure and USB failure converge on teardown: remove the
backend from API access, disable boost, drain/cancel transfers, release interfaces
and devices, deregister the client, free host devices and uninstall USB, restore
routing and role, release exclusivity and the sleep lease. Resources stay owned
while an SDK/hardware teardown is incomplete; cleanup retries rather than freeing
live transfers or admitting a racing owner. Unbinding an app waits for this process
before unloading its context. The completed error snapshot remains available until
the owning app retires its session. Pending ticket results cease to be available
when the session enters teardown; inspect the session error instead.

There is one 6 KiB internal worker stack and one static internal mutex. Bulk host
state and job buffers are PSRAM-only. The worker runs at SYS_PRIO_SERVICE_HI on
SYS_CORE_RADIO and yields between event pumps; no app thread runs inside callbacks.
The service has no UI dependencies. User-visible ready/error events are logged and
signaled with the configured LED policy; apps display the snapshot and ticket errors.

Validation: `test_session.py` injects task, power lease, host claim, USB creation,
routing, boost and power-check failures and retries failed teardown. `test_abi.py`
checks grants and stop-gate behavior. These are mocked host tests; physical USB
switching, unplug/replug and sustained transfers must still be tested on Highboy.

ABI 1.27 appends `usb_host->diagnostics(session, buffer, capacity)` to read the
retained failure stage as bounded NUL-terminated text. Existing ABI 1.26 layouts
and calls are unchanged. USBProbe now requires 1.27 and displays this stage above
the error code; charge/boost guard failures remain enforced. The firmware logs
battery validity, ADC, voltage, boost and thermal status for power-check failures.

The power-first ordering was compared with the local OrcSDR Tab5 implementation
(`apps/orcsdr-tab5/ui/main.cpp`, `begin_boot_device_staging` and
`service_boot_device_staging`). Its 350 ms startup delay is a useful sequencing
reference, not proof of Highboy supply stability: Tab5 uses a separate USB-A rail,
while Highboy must validate Type-C attachment before supplying VBUS. We do not
copy its automatic rail power-cycle recovery or bypass Highboy's power guards.
A detected VID/PID proves an earlier USB exchange, not sustained VBUS or transfer
health. LED and rail voltage under load still require physical verification.
