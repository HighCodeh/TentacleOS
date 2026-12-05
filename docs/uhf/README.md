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

# UHF reader service

UHF is an SD `.hb` app backed by native USB acquisition, available through ABI
1.29 with `usb-host` and `radio-rx` capabilities. Saving additionally requires
`fs-write`. The app sees copied snapshots and bounded start, stop, pause, clear
and save operations. Acquisition and teardown retain only native code/data, so
forced app unload cannot leave a callback into unloaded app memory.

The [USB transport](../usb_uhf/README.md) qualifies the inspected composite HID
layout. The NRP protocol parser validates framing, lengths and CRC-16/XMODEM
before emitting events. USB padding is skipped only outside a frame. A session
first requests reader information and requires an `NA7` identity, then sends
Stop and waits for its acknowledgement. Inventory uses the documented EPC-only,
antenna-1, single-shot request. The next request waits for the previous inventory
end and a 150 ms gap; requests never overlap. Reader identification, Stop and
inventory responses each have a two-second deadline. Errors stop the session.
No tag write, lock, kill, frequency, region, RF power or reader persistent
configuration commands are exposed or sent.

The verified vendor transport is primary. Keyboard reports are isolated from
system input; they are ignored for counting once vendor identity is established,
so a reader that mirrors EPCs through both interfaces cannot double-count them.
The fallback keyboard decoder accepts bounded printable US-layout text terminated
by Enter or Tab, suppresses held keys, and rejects rollover/control modifiers or
overlong lines. Loss, reconnect, pause and clear prevent partial lines from being
joined. Vendor EPC values are uppercase hexadecimal; RSSI fields remain diagnostic
raw protocol data and are not presented as calibrated measurements.

## Session and lifecycle

The worker holds the existing no-sleep and shared USB PHY leases, waits for
external VBUS to disappear, switches Type-C to source, waits for sink attachment
and enables the selected boost current limit, defaulting to 500 mA. It then waits
at least 350 ms after successful boost enable, checking attachment every 50 ms,
before routing the mux to P4 and installing USB host. Attachment is rechecked
after routing and host installation. The existing one-second power-guard schedule
is retained: the clock is refreshed after potentially blocking work and a due
check runs before proceeding, without postponing its deadline at host startup.
There is no new early cached guard at 350 ms: the battery service can still hold
a prior sample then, while boost startup already performs fresh charger checks.
No USB polling or reader command occurs before host acquisition. Cancellation and
the bench deadline are checked between phases and during route retries.
Battery telemetry freshness, the 3500 mV operating guard, boost faults and
thermal regulation remain checked. Type-C status retries are bounded at 500 ms;
USB enumeration is bounded at 15 seconds. The selected limit is not a measurement
of the reader's actual consumption.

Native console commands explicitly select the existing 500, 750 or 1400 mA
hardware steps; the default remains 500 mA:

- `uhf power` prints the selected, last-session and saved limits.
- `uhf power 750` or `uhf power 1400` selects that limit in RAM for the next
  normal UHF session.
- `uhf power 750 save` or `uhf power 1400 save` explicitly writes that allowed
  value to NVS namespace `uhf`, key `host_ma`; `uhf power 500 save` restores the
  saved default.

The setter rejects a running or stopping service. Start and configuration share
the same mutex, and each worker receives an immutable limit for all reconnects.
Normal 1400 mA sessions have the normal stop, reconnect and fault behavior,
without a ten-second bench deadline. The worker receives a separate immutable
bench flag; the current value alone never selects bench behavior.
Missing, invalid or unreadable saved values fall back to 500 mA; invalid values
and read errors are logged. A persistence error is returned without publishing
the requested RAM setting as successful. There is no automatic escalation,
change to other USB services, or `.hb` API for selecting the current.

The separate `uhf test1200` and `uhf test1400` commands arm one RAM-only bench
session at the named current. Either command with `cancel`, a successful normal
current selection, or a stop request
clears the arm. It is consumed when starting, including task-creation failure;
the normal selection returns to 500 mA and any saved 500/750/1400 mA profile is
left unchanged. Bench commands do not accept `save`; 1200 mA remains bench-only.
Selecting 1400 mA with `uhf power` selects normal operation and clears any arm.
`UHF_BENCH armed_ma` identifies the pending selection; `session_ma` retains the
consumed session's limit. The older `test1200` command retains its behavior.

`uhf poweronly` arms a separate 1400 mA, ten-second power-only session for the
next UHFView launch; `uhf poweronly cancel` clears it. This mode claims the shared
PHY, selects Type-C source and supplies guarded boost power, but never changes
the USB data mux, installs or polls USB host, allocates acquisition parsers, or
sends any USB/reader command. The displayed detail is `5V ON; power-only test`;
USB connection and vendor identity remain false. CC checks, the original periodic
battery/fault guards, cancellation and deadline cleanup remain active. Detach or
fault ends the attempt without retry. Cleanup removes power and restores the
Type-C role before releasing ownership. The native status distinguishes pending
`armed_power_only` and retained session `power_only`; normal selection and saved
profiles are unchanged. The arm is consumed even if worker creation fails.
Because this mode never starts the USB driver, its retained `UHF_USB` diagnostic
may describe an earlier USB session; `USB_POWER` and `UHF_GUARD` describe this
power attempt. The host sends no reader commands; the reader's autonomous behavior
is outside this power-only test.

The bench budget is 10000 ms from the first power-enable attempt, excluding the
wait for Mac removal and attachment. The deadline runs without enumeration and
never resets on USB reconnect. Physical detach ends the bench without a second
power attempt. Faults still stop immediately. Every bench exit removes USB power
before USB teardown, without waiting for a reader Stop response. The budget
includes the charger's startup work, the 350 ms settling period and USB routing
and installation. This is a
cooperative deadline: an in-progress bounded USB/I2C call can add latency, and an
electrical disable failure retains ownership and retries cleanup. It is not a
hard real-time 10.000-second cutoff. `uhf power` and `uhf status` retain the actual
elapsed time from first attempt through successful power-off in `UHF_BENCH`;
normal completion also places it in the existing display detail.

A failed 5 V start displays the exact retained charger stage and fresh voltage,
validity, VBUS, status and fault values. After reconnecting the Mac without a
reset, `uhf status` prints the complete `USB_POWER` record, including its timestamp
and field-validity flags. Startup fault history and current fault state are
printed separately after consecutive REG0C reads. `otg_command` reports the
accepted GPIO command, not a measured pin level. Cleanup does not overwrite that
enable-attempt record. A failed startup verification also retains a best-effort
REG03 read before rollback, to show whether hardware cleared `OTG_CONFIG`.
This is not a fresh ADC measurement of output voltage.
The diagnostic record does not change guards, current limits or retry policy.

Periodic power checks retain a native-only copy of the exact battery-service
snapshot and the original rejection criterion. `uhf status` prints `UHF_GUARD`
with getter result, validity/voltage/gauge/ADC flags, check/sample time and age,
battery and VBUS measurements, raw status, thermal state, both fault bytes and
the copied battery status text. It also labels the compatibility OTG flag as
`otg_reported`; that existing field includes an output-only GPIO read and is not
an independent electrical measurement. VBUS voltage requires its accompanying
ADC-validity flag. The error detail names the rejected criterion and shows both
latched and live fault bytes. The record is cleared on session start and retained
through cleanup. Capturing it performs no additional ADC or I2C transaction.
The record also retains raw REG02/REG03/REG0A from that same digital-register
sample, before cleanup clears OTG. These bytes remain meaningful when ADC
conversion is unavailable, provided the battery snapshot itself is valid; they
do not measure the GPIO output or the VBUS waveform. In particular REG03 exposes
the sampled OTG_CONFIG bit without relying on the output-only GPIO input read.

`UHF_USB` separately records enumeration-filter callbacks, rejected device
identities, NEW_DEV callbacks, opened devices, EP0 maximum packet size and the
last interface/open stage and error. Zero vendor reports alone does not establish
that USB enumeration never happened. Neither these diagnostics nor the charger
register additions change the `.hb` ABI.

The periodic `boost_fault` guard intentionally uses the driver's combined
latched/live fault value. A live byte of zero therefore does not imply that this
guard passed. Its existing policy remains unchanged; the diagnostic distinguishes
this case from invalid/stale data, insufficient voltage and thermal regulation.

USB-C attachment errors retain their exact host-sample reason: I2C failure,
ownership/role loss, or inconsistent STATUS. `uhf status` prints `USB_CC` first
and final register samples, validity bits, failing register, sequence and time
since boot. This is the latest failed or retried poll and can predate a clean
session. The [Type-C driver](../tusb_desc/README.md#type-c-role-and-power) permits
one completely fresh re-read for voltage-bit-only STATUS transitions; role loss,
detach, NACK and other inconsistencies remain failures.

Pause suppresses tag publication immediately and asks the worker to stop the
reader; it waits for Stop acknowledgement before another scan can begin. Clear
resets the inventory table and reading counters while keeping the session clock.
Stop and forced unload request cancellation. Cleanup attempts the documented
reader Stop, disables 5 V, drains USB ownership, restores mux/Type-C and releases
leases. Electrical or USB teardown failures retain ownership and retry; `running`
becomes false only after cleanup. Reconnect clears identity and qualifies the
reader again before resuming inventory. A normal physical detach removes power,
drains USB and restores the mux; reattachment repeats the full stabilization and
host-acquisition sequence. A USB logical reconnect with CC attachment and power
intact retains the host and revalidates the reader. No-tag scans are valid and do not imply
a disconnected reader.

Snapshots hold at most 64 distinct EPCs/text identifiers, each up to 128 characters
plus terminator, with read count and first/last observation times in milliseconds
since session start. Once full, existing identifiers still update; additional new
identifiers increment `dropped_tags` while total reads continue counting. A
snapshot also includes USB identity, connection/session state, total reports,
malformed/loss counters and the latest raw vendor report for diagnostics. Large
persistent data, parser state, queues and worker stacks live in PSRAM; USB transfer
buffers use the SDK allocator's required DMA memory.

## Evidence and limits

The matching USBProbe firmware was inspected at upstream commit
`4a9ccaeb2141f7d5b9b9191f358de00043529fc1`. Its `tos_usb_config_t` confirms that
the supplied probe requests 1400 mA. Its native `usb_app_session` enables boost,
waits 350 ms with 50 ms attachment checks, routes the mux and then creates USB
host. UHF now reproduces that startup order, while keeping its existing voltage
and fault guards. The separate 1400 mA bench profile reproduces the probe's
selected limit without changing normal or saved profiles. This is a controlled
reproduction of identified software differences; it is not evidence that either
current or ordering individually caused the previous faults, nor a claim of A7
hardware acceptance. No generic USB ABI or unrelated upstream service was ported.

### Read-only configuration diagnostics

The following queries are protocol/SDK evidence, not commands sent by the native
service or yet verified on this A7. Frames include CRC-16/XMODEM; send them at
byte zero of the vendor HID payload and zero-pad to 64 bytes. A hidapi report-ID
zero prefix is an API convention and is not part of this wire payload.

| Query | Complete frame | Expected response payload |
| --- | --- | --- |
| Configured RF read power | `5A0001020200002959` | Control `00010202`; repeated antenna ID U8, power U8 in dBm pairs. `0112` means antenna 1 at 18 dBm. |
| GPI1 trigger configuration | `5A0001010C00010093F2` | Control `0001010C`; start condition U8, command byte length U16, command bytes, stop condition U8, delay U16, level-upload switch U8. Multibyte fields are big-endian. |
| Reader work mode, SDK getter | `5A0001051200003B17` | Control `00010512`; mode S8, RS485 baud/data/parity/stop U8 each, RS232 baud U8. Mode values are not documented in the inspected sources. |

The [official NRP protocol](https://www.cykeo.com/wp-content/uploads/2024/10/RFID%E8%AF%BB%E5%86%99%E5%99%A8%E6%95%B0%E6%8D%AE%E9%80%9A%E4%BF%A1%E5%8D%8F%E8%AE%AE.pdf)
defines RF-power query in section 5.2.3 and GPI-trigger query in section 4.2.13.
GPI start conditions are disabled, low, high, rising, falling and either edge
(values 0 through 5); delay units are 10 ms. GPI availability on this A7 is
unverified. Section 2.2 describes initialization followed by idle, but does not
establish this unit's factory startup configuration.

Static inspection of the [official Android demo APK](https://www.cykeorfid.com/wp-content/uploads/2026/01/UHFReaderDemo_250226.apk)
confirmed `MsgBaseGetPower`, `MsgAppGetGpiTrigger` and
`MsgTestGetReaderWorkMode`. APK SHA256:
`c10846e5a55d4b47b90d244238ef205fbd822c53cb48801d66038ff2e4b13672`.
No vendor binary was executed. The work-mode getter is in the SDK test-message
family; its name and returned serial settings do not establish an automatic
inventory setting. No verified A7-specific query for inventory-on-power-up was
found. These diagnostics cannot establish startup current or explain a boost
fault without a response and electrical measurements.

### Captured behavior and checks

On 2026-12-03, the inspected reader answered a CRC-valid information query as
`NA7000000240715A0165` on macOS. Three single-shot EPC-only inventory requests each
returned a success acknowledgement, EPC `E2806A960000501F15191A78`, and a successful
inventory-end event; Stop also acknowledged success. This qualifies the exact
vendor framing and read commands on that unit. It does not validate High Boy
power, enumeration, performance, repeated navigation or recovery.

A later read-only Mac query on the same unit returned the CRC-valid RF-power
frame `5A00010202000201121880`, meaning antenna 1 configured at 18 dBm. The
three-second vendor-HID observation before those queries produced no reports.
It began after attachment, so it neither covers every power-on event nor proves
the RF stage was inactive. Only information and RF-power getters were sent; no
reader configuration was changed. The Mac response does not establish High Boy
operation or show that lowering RF power would fix the pre-enumeration failure.

On the same High Boy firmware, the A7 failed the 500 mA startup check with
latched/live boost fault `40/40`, while the known thermal camera subsequently
reached `READY` at 500 mA and produced 307 valid frames without parser errors or
drops. This establishes a load-dependent difference, not its electrical cause.
The 750 mA selection supports a bounded comparison; successful A7 operation at
that limit remains a separate hardware acceptance step.

A later 750 mA attempt also failed with live boost fault `40`. In the explicitly
authorized one-shot 1200 mA bench attempt, boost reached `READY` with zero startup
faults, but the service stopped after 449 ms at the USB-C attachment check with
`ESP_ERR_INVALID_RESPONSE`, before USB reports. That uninstrumented error cannot
distinguish an I2C NACK, role mismatch, or STATUS transition. The subsequent narrow
re-read fix and retained CC diagnostics have host-test coverage; they do not
establish that a voltage transition caused that physical failure.

The next recovered trial showed a successful bounded re-read after STATUS
`29` changed to `21`: VBUSOK fell while attachment and CC2 orientation remained
set. The service later stopped at its periodic power guard after 2011 ms,
displaying 3945 mV and live fault `00`; the omitted validity, thermal and latched
fault fields prevent identifying the rejected predicate retrospectively. This
is evidence of a reported VBUSOK decrease, not proof of a harmless startup ramp.
The following trial (attempt 9) identified that predicate: startup faults were
`00/00`, then the periodic sample contained latched/live faults `40/00` and the
service shut down after 2010 ms. Battery voltage was valid at 3929 mV from the
gauge, the sample age was 568 ms, thermal regulation was false, and the boost
current-limit readback remained 1200 mA. The same CC VBUSOK fall was recorded.
No USB reports or EPCs arrived. The app closed and Mac serial recovered without
a reset after the user reconnected it from the menu.

This establishes an intervening BOOST fault, not excessive steady current or a
specific failed component. TI assigns the same bit to OTG overload, VBUS
overvoltage and insufficient battery voltage during boost. A later gauge sample
cannot exclude a brief BAT-pin dip. This trial has neither valid fault-time VBUS
ADC data nor a fault-time REG03 read before cleanup, so the logs cannot distinguish
those electrical causes. The protection remains enabled; no further trial is
armed and no 1200 mA setting was persisted.

A read-only follow-up audit found no independent reachable OTG/REG0A writer
during the active V2.03 UHF session: charge/profile paths reject active OTG, the
ADC path preserves all REG02 bits except conversion control, and other USB
services require exclusive ownership. A power-input-policy iteration already
in progress can finish a REG00 write after the role changes; this is a source
race worth addressing separately, but attempt 9 recorded HIZ off and provides
no evidence that it caused the BOOST fault. This audit is not proof that every
possible firmware interaction is absent.

The subsequent rework serializes both input-current setters with boost changes
under the charger lock. It rechecks source/OTG state before REG00 access; a host
rejection or failed guard read never takes the input-isolation fallback. Input
updates may be deferred while the bounded ADC transaction owns the lock. The USB
transport also now rounds EP0 IN receive capacity to the device's maximum packet
size, while retaining exact setup `wLength` and descriptor-content validation.
Both fixes have production-code host tests and independent source review. Neither
fix by itself establishes resolution of the observed A7 BOOST fault; physical
acceptance remains separate.

In the reviewed power/USB sheets, U4 VBUS reaches USB5V through ferrite FB3 and
the HUSB320 senses USB5V through R91 (0 ohms). The C5-controlled mux enable is a
data-path control, not a series VBUS switch. R11 sets the input-current limit;
it is not the OTG output-current setting. These connections support investigating
the output rail and battery path, but do not identify a defective part or prove
the physical prototype matches the schematic. See the
[power hardware review](../bq25896/HARDWARE_REVIEW.md) and
[BQ25896 fault definitions](https://www.ti.com/lit/ds/symlink/bq25896.pdf).

Host checks:

- `python3 tools/uhf/test_protocol.py`: the 11 captured information/inventory/stop
  frames, exact command vectors, fragmentation, malformed lengths, CRC rejection,
  reset boundaries, maximum EPC size and fuzz input under UBSan.
- `python3 tools/highboy/tests/test_uhf_keyboard.py`: held-key suppression, line
  framing, key rollover, modifiers, overflow, keypad and loss boundaries.
- `python3 tools/highboy/tests/test_uhf_usb.py`: descriptor qualification, output
  padding, callback order, overflow and safe retained teardown ownership.
- `python3 tools/highboy/tests/test_uhf_power.py`: native power selection, NVS
  validation and failures, immutable session limits, lifecycle exclusion and CLI
  argument validation, plus one-shot bench arming/consumption/cancellation. The
  82 scenarios include normal 1400 mA operation beyond ten seconds, its saved
  profile, reconnect and fault guards, power-only mode, and both 1200/1400 mA
  bench profiles. They exercise the production
  worker with simulated time for no enumeration,
  physical detach, logical reconnect, deadline-crossing USB calls, early boost
  failure, cancellation before any attempt, and power-off retry before teardown.
  Startup assertions require boost success before 350 ms of settling with at
  least seven attachment checks, then mux routing and USB installation. Faults,
  cancellation, detach and deadline crossings are injected at the phase
  boundaries; normal reconnect must tear down and repeat the sequence.
  The original one-second guard deadline is preserved across routing and host
  installation, including delayed calls; an older cached fault does not introduce
  a new early check at the 350 ms boundary.
  Power-only cases trap every mux and UHF USB-driver call, proving zero calls in
  the actual worker and cleanup. They also cover mode capture, arming/consumption,
  task creation failure, cancellation, detach, startup/periodic faults, deadline
  completion and power-off retry without NVS writes.
  Guard diagnostics additionally cover 128 condition combinations against the
  original rejection expression, age/voltage boundaries, owned status copying,
  cleanup retention, and a worker failure with latched `40`/live `00`.

Firmware compilation and these host checks must be distinguished from physical
acceptance on High Boy after an explicitly authorized installation.
