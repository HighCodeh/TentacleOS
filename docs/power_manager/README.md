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

# Power management

The P4 service owns the persistent **Battery saver** preference and the display
state forwarded to the C5. It defaults to enabled and is saved in
`/sdcard/config/system.conf`; missing keys in older configurations use that default.
Settings > Power toggles it with checked persistence and rollback on save failure.

## USB input budget on V2.03

`Service/power_manager/usb_power.c` owns the system-lifetime USB input worker.
After charger and LED initialization, it polls the HUSB320 source snapshot and
programs only the BQ25896 input budget. The policy applies with the display on
or off, on either the UART bridge or native USB path; it does not depend on a
screen or on Bluetooth/Wi-Fi. Initialization failure leaves the boot input limit
at 500 mA and is recorded in the boot report.

| Observed source | BQ25896 input ceiling |
| --- | --- |
| Normal sink, VBUS present, consistent CC advertisement of 1.5 A or 3 A for at least 250 ms | 900 mA |
| Default USB current, disconnected, accessory, invalid/inconsistent reading or I2C failure | 500 mA fallback |

The fallback preserves the board's existing 500 mA policy; it is not proof of
USB enumeration or suspend-current compliance. CC default does not distinguish
a computer from a wall charger. USB-A chargers without a higher CC advertisement
stay at the fallback. The service never requests USB-PD voltages or enables OTG.

R11 = 390 ohms on the V2.03 schematic limits input through the BQ25896 ILIM pin
(355 A-ohms nominal / 390 ohms, approximately 910 mA; silicon tolerance applies).
The 900 mA software ceiling retains EN_ILIM; it cannot override that hardware
limit. See the [TI BQ25896 datasheet](https://www.ti.com/lit/ds/symlink/bq25896.pdf),
Input Current Limit and ILIM specifications. This is USB input current, shared
by the system and charger, not cell current. The battery policy still limits
charge to 384 mA / 4176 mV by default. The explicit, volatile laboratory override
described in the [charger documentation](../bq25896/README.md) requests 960 mA
nominal while retaining input limits. The battery worker separately maintains an absolute
4500 mV VINDPM threshold for 5 V USB sink input, with readback and refreshed ADC
after a change; see [charger input control](../bq25896/README.md#usb-input-current).
The sampled effective limit may be lower because
of ICO, input-voltage regulation or ILIM; 900 mA is a ceiling, not a guaranteed
measured draw. ICO and VINDPM remain enabled as previously configured. Board TS has not been qualified as cell temperature;
laboratory charging requires external cell-temperature supervision.

The high-budget polling interval is 20 ms; fallback polling is 250 ms. A lower,
missing or invalid advertisement drops the request on the first observed sample;
an upgrade requires fresh stability again. The HUSB320 driver checks sink role,
enable, attachment, orientation, VBUS, TYPE and matching STATUS reads. Failed
sink initialization is retried at most every 2 s, after reducing the input budget.
I2C transfers have bounded waits, but shared-bus scheduling and physical downgrade
latency still require hardware measurement; these are not hard real-time claims.

`bq25896_set_usb_input_limit()` owns REG00 after boot under a separate mutex.
The ADC conversion has its own mutex; it releases the register mutex between
polls so the input worker can verify or downgrade the source during conversion.
Register transactions and boost transitions remain serialized. Generic V2.03 register writes still reject REG00 mutations.
The worker reads back every applied limit, preserving external HIZ and forcing
EN_ILIM on. A transfer/readback error attempts HIZ input isolation and then the
worker retries 500 mA; the published applied current stays zero until verified.
A persistent bus failure cannot guarantee that a write reached silicon. The
worker clears only its own isolation on successful retry, never enables cell
charging, and leaves the battery fault/voltage/recovery checks in force.

`usb_power_get()` returns a synchronized snapshot, rejecting data older than
one second. `battery` reports CC advertisement, attachment, verified input budget
and separate `source=` / `control=` errors, plus the last HUSB320 register
accessed on a source failure. `control=ESP_OK` confirms the input-limit operation,
not successful USB-C detection. These are separate from the BQ25896 PSEL source code. The Battery
screen shows the actual sampled input register limit beneath USB voltage;
net cell current remains a separate field. Automatic source/input changes, including recurring I2C failures and recovery,
are diagnostic DEBUG logs only, deduplicated against the last reported policy
state and rate limited to one message per five seconds. This background polling
never triggers notification LEDs or INFO/WARN attachment messages. The `battery`
command and published snapshot retain source/control errors and the verified
input limit; conservative current fallback is unchanged. Initialization failures
still report errors and signal the error LED.

Host validation: `tools/power_policy/test_usb_power.py` covers source changes,
stability, downgrade, stale snapshots, initialization and control failures.
`tools/board_control/test_consumers.py` exercises the actual HUSB320 transactions;
`tools/highboy/tests/test_charge_profile.py` covers the actual REG00 path while
the ADC mutex is held, HIZ ownership, readback/transfer failures and unchanged
cell limits. These run with ASan/UBSan and are included in `tools/highboy/test.command`.

Reported hardware validation on 2026-11-22: the corrected app passed the USB-C
boot stage, detected a 3 A CC advertisement and raised the verified input limit
from 500 to 900 mA. The charger reported an effective 900 mA input limit, 350 mA
cell current with ICHG still 384 mA, no input-current DPM and no latched/live
faults. These are device register/ADC readings, not external current measurements.
Hardware acceptance still requires both cable orientations, charger-to-computer
swaps, disconnect/reconnect, screen sleep and real input/cell current measurements.

## C5 idle sleep

`Service/power_manager` checks boot readiness, Wi-Fi (including capture), BLE
resources (including failed cleanup), an active app session, Grok, ESP-NOW,
remote IR, queued asynchronous scans, OTA and the board outputs. Any active or uncertain owner vetoes sleep.
IR must be closed with hardware released; the amplifier must be disabled and
haptic reset asserted with known GPIO state. Radio enable preferences and active
connections are never changed to obtain sleep. The P4 skips idle requests while
amp/haptic outputs are active, unknown or pending; a confirmed BUSY reply also
avoids unnecessary wake handshakes during active radio work.

After the existing P4 board worker refreshes controls, it may send the revisioned
`SPI_ID_SYSTEM_POWER_STATE` request if the peer advertises `SPI_BOARD_CAP_SLEEP`.
`IDLE` permits a 500 ms parked interval; a fully off display selects `SLEEP`, up
to 1000 ms. Dimming alone does not select the longer interval. After a successful SLEEP
reply, the board worker waits up to 1000 ms before polling again instead of
waking the peer every 500 ms. Pending control notifications still wake it
immediately; failed or rejected sleep requests retain 500 ms polling. Disabling the
preference stops these requests; the next normal board poll wakes the peer.
Older C5 firmware receives no sleep requests.

The C5 sends the reply without queuing the usual next RX. Only after the TX
completion has returned DMA ownership does `Drivers/spi_slave` disable SPI,
release its wake guard and block the bridge task. Tickless idle/ESP-IDF decides
when all tasks and PM locks permit actual light sleep. Pending or unknown DMA
ownership, incomplete replies and failed PM initialization prohibit suspension.
The activity checks run again after the reply. Cached reply fetches do not repeat
the sleep operation.

GPIO23 (bridge CS, active low) wakes the C5. Its interrupt disables itself and
notifies the bridge task; timeout also resumes it. The task reacquires its wake
guard and enables SPI before arming RX. The P4 marks a potentially sleeping peer
before sending the idle request, including uncertain outcomes, and requires a
successful retryable transport HELLO before its next application command. A
wake-up clock can therefore be discarded without replaying a mutating command.
Transport sessions, response caching, RAM and board epochs survive light sleep.
The board heartbeat and supervisor continue with their existing budgets.

C5 defaults enable PM and tickless idle. Maximum CPU frequency remains the
configured 240 MHz; idle DFS can use 80 MHz. A permanent bridge wake guard is
released only inside the negotiated parked interval. Peripheral power-down is
disabled, preserving the digital GPIO wake path. Board output pins opt out of
GPIO sleep isolation so amp/reset/USB/IR levels remain stable; INTN retains its pull-up. A partial PM initialization
keeps the bridge awake and omits its sleep capability. Direct C5 UART OTA is
covered by the OTA guard; ordinary P4 console use remains available.

This negotiated C5 mode is light sleep: timers and housekeeping still wake it.
P4 light sleep and the separate 10-minute deep-sleep transition are described
below. Deep sleep is never used to pause an active C5 session.

## C5 memory placement

Enabling the SDK PM code increases linked internal RAM use. To retain the
existing CI floor and C5 radio-memory configuration, the bridge stream queue
and wire-format AP scan snapshots use checked PSRAM allocations. The queue is
allocated before bridge workers start; snapshots are allocated before accepting
their first scan. Allocation failure rejects the dependent operation, with no
internal-RAM fallback. Both allocations live until reboot because persistent
workers and the generic result pipe retain references. Stream producers are
task-only (including Wi-Fi task callbacks); ISR calls are rejected. SPI DMA
buffers/descriptors, PM locks, counters and synchronization remain internal.

## Validation

Host tests execute the production idle guards, PM/DMA transition and P4 transport
helpers with fake clocks/SDK calls: pending DMA, an asserted CS, delayed wake,
PM failures, every activity veto, configuration round-trip and failed-save
rollback. These are not electrical wake-up or current measurements. Both app
images are required for this feature; app-only updates do not install assets.
Validate on hardware with Wi-Fi/BLE disabled, screen on/off and rapid wake plus
audio/haptic commands; then repeat with each active operation and confirm it
continues. Compare current draw and check that no false link resets occur.

## P4 CPU power-manager support

P4 PM and tickless idle are enabled, with equal minimum and maximum CPU clocks. Light sleep
is initially disabled and enabled only by the idle coordinator below.
Companion policy/state APIs work independently of the P4 PM compile-time gate.

## Overview

- **Location:** `firmware_p4/components/Service/power_manager/`
- **Header:** `include/power_manager.h`
- **Sources:** `power_manager.c` (esp_pm setup + lock), `power_manager_usb.c` (TinyUSB bus callbacks)
- **Dependencies:** `esp_pm`, `esp_log`, `esp_err`, `tusb` (for the USB callbacks)
- **Gated by:** `CONFIG_PM_ENABLE`. When P4 PM is off, its CPU lock/configuration operations are no-ops (USB state and companion policy are still tracked); the P4 stays at a fixed frequency.
- **Why Service (not Core):** `power_policy` lives in Applications, which cannot depend on Core (Core already REQUIRES Applications, so that edge would be a cycle). Both Core (transitively) and Applications reach Service.

## Power model

P4 starts at a fixed `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ` (400 MHz on revision 3).
Only while the idle coordinator enables automatic light sleep does the PM policy
allow CPU frequencies from 100 MHz to that maximum. Disabling light sleep restores
the fixed maximum. Disconnecting USB alone does not select 100 MHz. During actual
light sleep the CPU clock stops; 100 MHz is the minimum between sleep intervals,
subject to SDK power locks.

The earlier battery-triggered DFS policy was withdrawn after `psram tx trans
underflow` boot loops. This narrower sleep-only policy still requires hardware
validation: the pinned SDK also changes MEM_CLK from 200 to 100 MHz at the lower
CPU frequency. The earlier failure's electrical/software root cause is unconfirmed.
PSRAM configuration and its error interrupt remain unchanged.

The existing `power_manager_no_sleep_*` API retains its ref-counted
`ESP_PM_CPU_FREQ_MAX` lock, which also excludes automatic light sleep while
clients are active. External USB power without suspend, or disabling Battery
saver, retains another hold. The explicit 10-minute deep-sleep path and C5
power policy are unchanged. Automatic P4 light sleep remains separately guarded
by the idle coordinator; it must be validated on hardware too.

Home pauses its decorative animation and date timer while dimmed or asleep and
resumes them on wake. Closing Home deletes its animation and timer. Other
screens' operational timers are not globally paused. Button sampling remains
5 ms while awake. The esp_timer skips missed events during sleep instead of
waking the CPU for each sample; GPIO wake resumes debounce and normal input.

These are software policy changes, not measured battery-life improvements.
UART, display, storage and SPI operation across sleep/wake need device validation;
compare average battery discharge current with the same screen/radio settings.
Do not infer consumption from the filtered voltage percentage. The BQ27220 SoC
remains unqualified; the firmware does not invent a calibrated capacity or
remove the voltage filter to make the percentage appear more responsive.

### Manual deep-sleep test

Settings → **Deep sleep** opens a dedicated status screen and arms the same
request. The screen shows remaining time, the current blocker and any final
entry stage/error without a UART connection. Radio blockers require a fresh C5
status observation; other rejected idle requests show the board-service reason
instead of incorrectly attributing every rejection to Wi-Fi/Bluetooth. It is eligible for manual sleep
with the display on; automatic sleep remains restricted to Home/main menu.
BACK or programmatic navigation cancels a pending request; OK retries after
failure/expiry. The last failure stays visible until retry/cancellation. No
settings are written. It sleeps as soon as admission permits, not after a fixed
30-second delay.

Run `p4 light-sleep` from Home/main menu to turn the display off immediately
and evaluate the normal light-sleep guards. The UI timer consumes the request;
the console never touches LVGL. Battery saver, USB, radio and resource checks
still apply. Unplugging USB after this command allows admission once guards clear.
Any button wakes the display. Saved brightness and inactivity settings are unchanged,
even when automatic screen-off is disabled. This does not arm manual deep sleep;
the normal automatic deep-sleep policy remains active. Requests from other screens,
with a dialog/display hold or held buttons are refused.

Run `p4 sleep` at the P4 console. It arms a one-shot request for 30 seconds,
with a minimum two-second delay for console output. Enable Battery saver, return to Home/main menu,
stop radios and apps, then unplug USB power. Once the existing idle/resource
checks permit it, the board-service worker uses the normal SD/C5 sleep sequence
without waiting for display-off or the ten-minute idle timer. It does not write
settings or force-close active work. `p4 sleep-cancel` cancels a pending request.
A timeout or failed entry consumes the request and reports a warning; issue the
command again to retry. BACK remains the wake source. This command does not
change the automatic sleep timeout or BACK hold behavior.

## P4 automatic sleep and wake

`power_sleep.c` coordinates sleep from the existing board-service worker, whose
stack is internal RAM. The UI only publishes a synchronized snapshot; no SPI
wait, filesystem unmount or sleep entry occurs under the LVGL lock. A missing or
stale UI snapshot (1.5 seconds) vetoes sleep. No extra worker or bulk buffer is
allocated.

With Battery saver enabled, **Home or the main menu**, display fully off,
valid battery telemetry and no external power, the coordinator may enable IDF
automatic light sleep. All buttons wake it. Dimming alone is insufficient.
Native USB/host/MSC ownership, loaded `.hb` apps, resource grants other than the
native UI display, PM client leases, held buttons, and a missing/rejected/stale
C5 idle acknowledgement veto it. The C5 checks Wi-Fi, BLE, captures, audio,
haptics and its other owners as documented above. Active operations are never
stopped merely to obtain sleep. Other screens conservatively keep CPU sleep
disabled. Disabling screen auto-off also prevents this automatic sleep policy.

The C5 ESP-NOW sleep guard checks actual driver ownership, not the saved chat online
preference. An unused chat configured online does not block idle or deep sleep.

On the first successful automatic light-sleep enable per screen-off cycle, P4
requests the configured error/warning/info LED sequence. This indicates admission,
not proof that the CPU has already slept. When the display wakes, a themed toast
reports `Light sleep: X.Y s` (milliseconds below 0.1 s). If no successful sleep
occurred, the toast instead reports the last SDK rejection, timer gaps too short,
or no attempts (busy/blocked). Early returns before the SDK records a result are
reported as `Sleep failed before entry`, never as a fabricated error code. The last category is not a diagnosis of a particular
driver. Cumulative completed/rejected/skipped counters are sampled at screen off
and wake, so earlier sessions cannot supply the reason for a later zero-duration cycle.
`CONFIG_PM_LIGHT_SLEEP_CALLBACKS` and `CONFIG_ESP_SLEEP_DEBUG` supply the SDK's
measured sleep-call duration and result. The exit callback accumulates only successful
attempts under a short critical section; it never logs, allocates or touches LED/UI.
The duration includes SDK entry/exit overhead and is not a hardware clock-gated-time
measurement. Time awake with the screen off and rejected attempts are excluded.
While automatic sleep is enabled, the board worker samples SDK PM locks every
five seconds, outside SPI/UI critical sections. `esp_pm_dump_locks()` writes into
a bounded streaming parser in task context, not to UART or storage. Only the first
active lock name and cumulative sampled/blocked counts are retained. The parser
expects the pinned IDF dump columns; inactive locks and headings are ignored.
The SDK `rtos0/rtos1` locks are excluded: the sampling task itself necessarily
holds its core awake, so those names cannot diagnose a peripheral blocker.
If no sleep callback ran, wake feedback shows an observed lock name, or explicitly
states that no PM lock was observed. An observed lock is evidence at sample time,
not proof it remained held for the entire screen-off interval. Busy tasks or a
peripheral skip callback can still prevent sleep without a persistent PM lock.
The transient stdio stream is closed after each sample; no bulk buffer or worker
is added. Host tests cover active/inactive locks and previous-session isolation.

The diagnostic context uses the pinned IDF 6.1 private sleep-context API; reassess
its result semantics when upgrading IDF. Host policy tests cover rejection and
accumulation; LED/display tests cover sequence order, mute, cancellation and toast.

The SDK still decides actual light-sleep intervals from runnable tasks, timers
and peripheral PM locks. Board output pads retain their configuration so chip
selects, reset and power controls do not float; unused inputs keep the SDK's
GPIO reset workaround. This is not continuous sleep or zero standby current.

After **10 continuous minutes of eligible idle**, the same worker attempts deep
sleep, provided the display is off. Eligible idle starts before display-off, so
the screen timeout is not added to the ten minutes. Input or any veto resets the timer, so time spent in a capture or other
operation does not count. Resource admission and PM leases are fenced, bridge
recovery and transactions are excluded, the C5 idle acknowledgement is checked
again and the microSD is unmounted. Open files or a busy card reject the
transition. New acquisitions are rejected during this short final transition.
No uncommitted application data is discarded to force sleep.

**BACK (GPIO6, active low) wakes the P4 from deep sleep.** Other buttons and USB
connection are not configured as deep-sleep wake sources. With the advertised
`SPI_BOARD_CAP_DEEP_SLEEP` capability, P4 sends `SPI_POWER_DEEP` while retaining
the bridge lock. C5 acknowledges only when its idle guards permit suspension;
after the response completes and DMA ownership is returned, it checks those
guards again, disables SPI and enters native deep sleep without timer/GPIO wake.
The acknowledgement means acceptance, not a measurement of sleep entry. A late
veto or local driver failure leaves C5 awake rather than stopping active work.

P4 holds both C5 reset/boot controls **low (released)** during sleep. An RTC-retained
intent marker makes P4 boot pulse the existing C5 physical reset line; no new IRQ
wire is required. Lost responses or a cancelled P4 suspension also trigger this
reset recovery. An explicit BUSY/unsupported rejection does not reset the C5.
Both firmwares must be updated; an older C5 without the capability prevents
P4 deep sleep rather than receiving an unknown command. Normal RAM,
UI navigation and bridge sessions are lost, as expected for deep sleep; saved
configuration remains on storage. This does not enable charger ship mode.

Failed admission, GPIO preparation, storage unmount or rejected sleep entry
unwinds its guards and restores storage if it was unmounted. A later complete
idle interval may retry. Boot releases BACK's RTC configuration before normal
button initialization. Hardware acceptance must verify BACK wake, C5 restart,
retained output levels and actual discharge current on this board revision.

Host tests: `tools/power_policy/test_sleep.py` exercises the production coordinator
with a fake clock, every activity veto, continuous-idle timing, wake/configuration
failures, admission/flush failures and cleanup; it also runs the real resource
admission gate. `test_power_policy.py` covers lease exclusion and PM-disabled
behavior. `tools/highboy/test_board_pins.py` checks reset polarity, wake mask and
output retention with GPIO fakes. `test_companion_sleep.py` covers native C5
sleep entry, DMA ownership vetoes and restoration on preparation failures.
`tools/spi_transport/test_sleep_command.py` verifies that the final sleep command
retains the P4 bridge lock on success, rejection and transport errors. These do not substitute for a physical
sleep/wake test or establish a battery-life improvement.

## USB / external-power gating (item 41)

Two independent inputs feed a single internal wake hold:

- **VBUS / external power** from the charger (battery service) via `power_manager_set_external_power`.
- **USB bus lifecycle** via `power_manager_set_usb_suspended`.

The internal rule is `want = (external_power && !usb_suspended) || !battery_saver`. When that transitions true the manager takes one `CPU_FREQ_MAX` hold; when it transitions false it releases it. This pins CPU frequency while plugged in and not suspended, or when Battery saver is disabled.

`power_manager_usb.c` provides the strong TinyUSB bus-lifecycle callbacks (TinyUSB declares them weak). They only fire when native P4 USB is up (mux switched to native); on the default UART-bridge path TinyUSB is not installed and plugged-in state comes solely from VBUS. Mapping:

| TinyUSB callback | USB suspended input | Effect |
|------------------|---------------------|--------|
| `tud_mount_cb` / `tud_resume_cb` | not suspended | hold wake lock (if external power) |
| `tud_umount_cb` / `tud_suspend_cb` | suspended | release wake lock |

## API Reference

### `power_manager_init`
```c
void power_manager_init(void);
```
Call early in boot. Creates and acquires the shared guard before configuring the fixed clock. The guard becomes the USB hold when required, or is released after publication. Repeated successful init is idempotent. Failed release/delete keeps a pending handle for a later init retry. No-op when `CONFIG_PM_ENABLE` is off.

### `power_manager_no_sleep_acquire`
```c
esp_err_t power_manager_no_sleep_acquire(void);
```
Hold the CPU at maximum frequency. Ref-counted: every acquire needs a matching release. Returns `ESP_ERR_INVALID_STATE` if the lock was never created; `ESP_OK` otherwise (also `ESP_OK` as a no-op when PM is disabled).

### `power_manager_no_sleep_release`
```c
esp_err_t power_manager_no_sleep_release(void);
```
Release one hold taken with `power_manager_no_sleep_acquire`. Same return contract as acquire.

### `power_manager_set_external_power`
```c
void power_manager_set_external_power(bool present);
```
Report external power (USB/charger VBUS) presence. Idempotent; recomputes the internal USB wake hold.

### `power_manager_set_usb_suspended`
```c
void power_manager_set_usb_suspended(bool suspended);
```
Report USB bus suspend state (from `tud_suspend`/`tud_resume`, and treated as suspended on umount). A suspended host drops the plugged-in hold. Idempotent.

### `power_manager_external_power`
```c
bool power_manager_external_power(void);
```
True while external power (VBUS) is present. Always valid regardless of `CONFIG_PM_ENABLE`, for battery-vs-plugged policy decisions.

## Tunables

| Symbol | Location | Value | Meaning |
|--------|----------|-------|---------|
| `PM_FREQ_MHZ` | `power_manager.c` | SDK configured maximum | Awake CPU frequency and sleep-policy maximum. |
| `PM_SLEEP_MIN_FREQ_MHZ` | `power_manager.c` | 100 MHz | Minimum only while automatic light sleep is enabled. |
| `CONFIG_PM_ENABLE` | P4 sdkconfig | - | P4 CPU PM gate; companion policy is independent. |


## Hold accounting and failure behavior

USB/VBUS inputs, the applied USB hold and client reference counts are serialized
with one critical section. The IDF PM acquire/release operations are ISR-safe;
creation/configuration/deletion and logs remain outside that critical section.
Input values received before init are retained and reconciled after configuration.
The applied USB hold changes only after a successful PM operation. Repeating the
same input retries a failed operation instead of silently treating it as applied.
Clients cannot release the manager's USB/initial guard: a release without an
outstanding client acquire returns `ESP_ERR_INVALID_STATE`. Failed operations
preserve their reference counts, and reference overflow is rejected.

An acquire failure leaves the prior applied state unchanged and logs the error;
it is not reported as a successful wake hold. A failed initial guard acquisition
prevents PM configuration. Init failure releases/deletes only resources
it owns, retains failed cleanup, and retries it before another configuration.
Hardware wake and current measurements remain necessary.

`python3 tools/power_policy/test_power_policy.py` tests the real manager with
ASan/UBSan, PM enabled/disabled and real concurrent host threads. Coverage includes
pre-init inputs, init/guard/configure failures, retained cleanup/retry, USB input
retry, client balance, concurrent USB/client transitions and the disabled no-op
contract. Actual sleep/wake, USB/UART behavior and current draw remain #135 bench
acceptance.

## V2.03 shutdown and C5 recovery

The UI power-off path acquires the bridge maintenance guard before arming the
BATFET cut. If recovery already owns the bridge, shutdown is deferred and can
be retried; an I2C power-off failure releases the guard. Successful shutdown
retains it. The charger uses a dedicated REG09 ship-mode write, preserving the
V2.03 generic-register guard, and waits for ongoing ADC ownership before arming
the delayed cut. A charger timeout is shown separately from other failures; the
failed request leaves application navigation and storage mounted for retry.
See [charger shutdown](../bq25896/README.md#manual-shutdown) for sequencing and
host-test scope. The restart/shutdown hook additionally disables new automatic
C5 recovery. See [bridge manager](../bridge_manager/README.md).

Once the charger acknowledges the delayed cut, the power policy also closes
[LF RFID admission](../rfid/README.md#architecture-and-ownership) until reboot.
This happens before the outgoing screen closes. The final screen can
remain powered via USB. The normal UI power timer now
checks pending LF shutdown at most once per second, without reissuing the
charger command. A pending owner keeps its reservation for cleanup. The
[LF driver](../lf_rfid/README.md) checks the shutdown flag before reactivation,
further RMT submissions and each new diagnostic wait. This is independent
of the one-second UI retry. After the worker releases its reservation, the
power task checks both digital LF outputs low. A high level or failure
to read either output keeps the USB shutdown screen in the error state.
A new field-off error produces a log, LED alert and notification. The same
outstanding error does not repeat the alert. If the original timer was
unavailable and cleanup is pending, the policy attempts to create that
same timer once. A second allocation failure remains visible on USB.

The normal storage unmount still runs immediately. If the RFID worker was
active and unmount returned `ESP_ERR_INVALID_STATE`, the policy retries
unmount once after that worker finishes, provided the card remains mounted.
If the card has disappeared, unmount remains unconfirmed. The
[USB screen](../ui/README.md#companion-power-off-handoff) reports pending
cleanup or a failure and withholds the unplug prompt. The single retry
never repeats a file mutation. Bridge or charger refusal leaves RFID
admission unchanged. Sleep and normal screen changes also leave it open.

## Ethernet-sharing leases

The [P4 sharing service](../ethernet_share/README.md) retains its no-sleep lease
until USB power and host resources are released. USB input-budget polling does
not reinitialize HUSB320 or program sink input limits during host ownership.
C5 also treats an active Ethernet-router session as a sleep blocker.
