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

# Native LF antenna driver

Source: local **High Boy V2.03 schematic, 2026-10-19**, sheets 2 and 4.

| Signal | P4 GPIO | Circuit |
| --- | ---: | --- |
| Carrier drive | 2 | R60/T4 drives the T3/T5 push-pull stage and J7 coil |
| Load modulation | 11 | R37/R38, T2 and R40 load/shunt path at J8 |
| Carrier feedback CL | 15 | U12 LMV331 comparator |
| Demodulated data DA | 16 | U11/U14 analog demodulator/filter |

LEDC now drives **GPIO2**, while emulation uses GPIO11. Programming modulates
GPIO2 through RMT with a 125 kHz carrier. RX uses GPIO16 at 1 MHz resolution,
partial DMA callbacks and a 15 ms idle boundary. Automatic detection alternates
two-second acquisition windows at 125 kHz/50% ASK and 62.5 kHz/25% PSK.
See [reader phases](../rfid/README.md#reader-phases-and-field-diagnostics)
for settling, shutdown gaps and short deadlines. PSK
waveforms and the demodulated input are different signals; tests model the phase
output explicitly. NFC remains on its separate ST25 coil and shares the frontend
interlock (including the D1/control connection), not the LF GPIO waveform path.

The [P4 kernel](../../firmware_p4/components/Core/kernel.c) calls
`lf_rfid_init()` after installing the GPIO interrupt service and before
SPI startup. It records the optional `rfid-lf` stage in the
[boot map](../boot_report/README.md). This also runs before safe-mode
selection. The counter remains disabled. The [RFID menu](../rfid/README.md#native-navigation)
checks the microSD library without starting a radio operation.
A later initialization request can retry a failed stage
without overwriting the boot result.

Initialization writes low to both output latches before it enables the pads.
It attempts both writes even if the first fails. If the writes or the pad
configuration fail, cleanup retries that step. Until it succeeds, a checked
stop also retries it, including after a failure before initialization finished.

The [output helper](../../firmware_p4/components/Drivers/lf_rfid/lf_rfid_output.h)
restores a control to plain GPIO when switching the bench load route or
closing an output-capable RMT channel. In ESP-IDF v6.1, `gpio_reset_pin()`
enables a pull-up on an output-capable pin. The LF driver now preloads zero,
requests `GPIO_PULLDOWN_ONLY` and uses `gpio_set_direction` to return
the matrix to GPIO output. A failed latch write prevents routing that pad
to the latch. Both pads get a restoration attempt on RMT close. An error
retains ownership for checked cleanup. GPIO11 also reaches the
[expansion header](../pins/README.md#connecting-external-modules). Software
cannot establish the pin voltage during a transition or exclude external drive.

`lf_rfid_check_idle_outputs()` requires an initialized, idle LF driver.
It briefly claims the frontend, enables the digital input path on GPIO2 and
GPIO11 without changing the output route, samples both and releases the claim.
On ESP-IDF v6.1 a pad configured only for output always reads zero. The driver
enables both input paths before interpreting either sample, including after
a route change. Both results are valid only on `ESP_OK` or
`LF_RFID_ERR_OUTPUT_HIGH`. The latter means at least one pin read high.
`lf_rfid_get_feedback_levels()` reads CL and DA separately for console status.
It returns `ESP_ERR_NOT_FINISHED` without reading either input if a reset or
a checked stop needs a retry. Neither call starts the carrier or pulse counter.

Passive detection takes the frontend claim before checking LEDC shutdown and
both low outputs. Each 100 ms window counts CL with PCNT and DA transitions
with a GPIO interrupt. Both outputs are sampled again after the counter
stops. A high level or a failed check discards the window. This also
applies to the passive precheck of the load-path diagnostic. Its output
route stays unchanged if the second check fails. No RMT buffer is allocated for this operation. Active
tuning reads the same feedback path under the service reservation. The
requested carrier and duty are retained separately from timer feedback.
The driver rejects a zero frequency or a deviation greater than
`ceil(requested_hz / 1000)` Hz. It checks at initialization, before enabling
or resuming the carrier and when restoring the nominal timer after the
load-path diagnostic. At 125000 Hz the inclusive tolerance is 125 Hz.
A failed initial check unwinds the counter and interrupt resources. A
failed restoration retains the claim until a checked stop succeeds.
`lf_rfid_field_frequency()` returns zero while the setting is invalid.
An unchanged timer
must retain its exact reading through a pause. In the 80 MHz P4 divider
model, all 77501 integer targets in range fit this tolerance. The largest
rounding error is 122 Hz. An 8-bit LEDC period spans 256 ticks.
The driver rounds the requested duty
in thousandths to the nearest tick and checks both LEDC frequency and duty
after each active window. A changed register invalidates the sample and
requires checked shutdown. For a request of 456 thousandths the nearest
setting is 117 ticks, reported as 457 thousandths. Passive measurements
leave timer values zero. `carrier_duty_permille` describes the LEDC register.
The service and driver share `lf_rfid_in_drive_band`, `lf_rfid_drive_valid`,
`lf_rfid_timer_frequency_matches` and the tick conversions. The service
checks the complete window before replacing its last sample. For passive
presence it uses `lf_rfid_external_field_present` on the measured frequency.
Physical duty, pulse jitter and coil voltage still need instrumentation.

The [timer preview](../rfid/README.md#reader-phases-and-field-diagnostics)
uses the same high-time rounding helpers as the driver. The P4 selects
`LEDC_USE_PLL_DIV_CLK` (80 MHz). The SDK uses eight fractional divider bits
and rounds to nearest, with halves rounded up. The period of 256 ticks
cancels the Q8 scale. The divider register is therefore the rounded source
rate divided by the requested rate. Applying the same calculation to that
divider gives the estimated Hz. A setting of 571 corresponds to 140105 Hz,
so the reverse conversion limits the request to 140000 Hz. Input pairs
outside 571–1280 and 26–230 high ticks are rejected. The four-decimal
display uses the original ratios before integer rounding, with ties to even.
It preserves the target and the integer values in TIMER. The preview has
no access to peripherals. Actual timer feedback still comes from
`ledc_get_freq` and `ledc_get_duty` during a Tune job.

The counter increases on rising edges. It has a high-limit watch point at
30000 with the ESP-IDF accumulator enabled. This preserves counts across
a wrap caused by an out-of-band input or a delayed task. Clearing the unit
before each chunk clears the accumulated count as well. CL frequency and
the reported DA edge rate use the measured elapsed time. A nonpositive
interval or a negative count invalidates the measurement. The reported
window length is the requested duration. Counter interrupt latency and
multiple overflows during interrupt starvation still need bench verification.
`lf_rfid_external_field_present` checks 80000–200000 Hz inclusive in the
passive detector. Both `rfid listen` and the asynchronous detector use
this predicate. A passive report may have a measured frequency outside
this band. The report's legacy `carrier_present` member refers to the
62500–140000 Hz drive and loopback range. The self-test precheck refuses a
carrier in either band.

The tuning worker can gate the drive between finished measurements with
`lf_rfid_field_pause()` and `lf_rfid_field_resume(hz, duty_permille)`.
They require the calling task's exclusive LF reservation and an active LF
claim. Pausing gates LEDC channel 7 idle-low and checks both GPIO outputs.
The timer, pin route and claim stay in place. During a pause
`lf_rfid_field_is_on()` is false and `lf_rfid_field_is_paused()` is true.
A plain start, a second pause, an active or passive measurement and a new
RMT channel are refused. Closing a previous RX channel preserves the claim.

Resuming at the previous settings enables the LEDC output without resetting
the timer. A changed frequency or duty is set while the output is gated.
Only in-range requests are accepted. After a hardware error, cancellation or
timeout the owner follows the checked stop path. A failed pause or shutdown
prevents further changes until shutdown succeeds. This is a task-level
control for tuning. There is no wire command for unrestricted output
switching. Timing, output levels and phase continuity need board measurements.

An unreserved `lf_rfid_field_stop_checked()` reads back both digital
controls after the SDK acknowledges the stop and any route restoration.
A high pad or a failed input enable after a manual drive keeps the existing
claim until the next successful stop. A failed observation while already
idle reports the error without creating a claim. This check also runs
after incomplete initialization, once pending cleanup has succeeded.

For a reserved operation, the owner stops the peripherals and releases
its resources. At final power-off, the power task repeats the checked
stop without a reservation and verifies both pads before confirming LF
shutdown. New initialization requests are refused until reboot. These
checks do not measure the analog load, settling time or coil voltage.

A nonblocking atomic flag serializes initialization and deinitialization,
manual output changes, idle checks, PCNT measurements and the load-path
diagnostic with `lf_rfid_field_stop_checked()`. The caller checks frontend
access before and after acquiring the flag. A conflicting stop returns
`ESP_ERR_INVALID_STATE` so that [power-off](../rfid/README.md#architecture-and-ownership)
can retry. This matters for console requests without a task reservation.
The final screen must not report field-off while another task is still
enabling LEDC. The individual field state, pause state and frequency
readouts are atomic. They do not represent one simultaneous sample.

The driver checks the [final power-off flag](../rf_frontend/README.md#native-lf-rfid)
even on a previously held claim. It checks before LEDC activation or
resumption, before switching to the load route, before a new PCNT chunk
and when submitting new RMT work. A refusal returns `ESP_ERR_INVALID_STATE`.
An in-flight SDK operation can still be pending. Status and cleanup remain
available. The owner must finish the checked stop. A complete 100 ms
measurement remains reportable. A longer measurement interrupted before
its next chunk returns no partial report.

Measurement cleanup first closes the DA window under the same internal
spinlock as the GPIO handler. An in-flight handler finishes before teardown
returns any borrowed storage. The ISR ignores notifications while disarmed,
including ones arriving during a failed disable. The gate opens only after
the SDK enables DA. Carrier feedback uses PCNT, so its GPIO interrupt stays
disabled. Shutdown attempts both pin disables even if the first fails, then
stops and disables PCNT. A failed step retains its state for the next
checked stop. Do not start another measurement until that stop succeeds. The driver also
checks both GPIO writes, LEDC stop and the restoration of the normal output
route after a load-path test. It holds the claim on shutdown failure. The
self-test checks shutdown before and after measurement. A high drive or
load reading blocks the self-test, a new LEDC field, passive sampling, the
load-path test and a tuning adjustment. A failed input enable also aborts
the check. The self-test records this specific high-level fault in
`is_idle_high` so the console can distinguish it from timer errors even
when the initial static check returns the legacy `ESP_ERR_INVALID_RESPONSE`.
These instantaneous readings do not verify the analog power stage.

The UART load-path diagnostic accepts 306–10000 Hz and 20–2000 ms. With
the same 80 MHz clock and 256 ticks per period, the Q8 divider is the
rounded ratio of 80000000 to the requested frequency. The v6.1 LEDC driver
limits the divider to `0x3FFFF`. Requests of 305 Hz and below exceed that
limit. The command rejects them before touching the pins.
Before enabling the load, the driver applies the same frequency check as
for the carrier. The UART test checks for final shutdown between requested
waits of at most 100 ms. A late wake reduces the remaining wait against
the original deadline. A shutdown request suppresses success and triggers
route restoration. Actual latency depends on task scheduling.

The task holding the LF reservation opens RX and allocates its PSRAM buffers
before enabling the reader field. Each channel registration carries a generation.
Callbacks must match both the generation and the active handle. After the last
event, the task drains the FIFO before rearming. The `out_complete` result of
`lf_rfid_rmt_receive_read()` indicates that the last block was consumed, even
when it contained no pulses. A partial read never requests another SDK transfer.

`LF_RFID_RMT_QUERY` reserves both channels under the same owner and generation.
For the [EM4305 public configuration inquiry](../rfid/README.md#memory-plan-and-public-configuration)
the worker arms DMA RX on GPIO16 before submitting a finite carrier envelope
on GPIO2. TX uses 48 peripheral symbols without DMA and up to 32 pulse halves
in a separate 64-byte PSRAM buffer. GPIO11 stays low. The LEDC field must be
off. The driver refuses a submission if RX has ended, is copying, has queued
data or has failed. The caller drains replies only after submission, checks
both completions and closes both channels even on cancellation or timeout.
The field ends with the single transaction. No rearm or automatic retry is
available in this mode. The worker owns timing and verification of the reply.

Close stops callback admission before releasing resources. An in-flight DMA
copy retains its buffers and returns `ESP_ERR_NOT_FINISHED` to the closing
task. Only that task can retry close. The driver rejects another TX submission
on the same open channel even after an uncertain SDK return. Emulation repeats
inside the encoder until close. Programming has one finite transaction.

The DA divider R56/R59 (33 kΩ/20 kΩ) suggests approximately 1.26 V for a 3.3 V
source, below the approximately 2.48 V P4 high-level threshold. Confirm component
population, actual voltage, comparator polarity, antenna resonance and the
T3/T4/T5 assembly against the board before accepting RF operation. Software cannot
repair an electrically invalid input level. The PCNT unit stays disabled at idle
and releases its SDK power lock after measurements.

The driver owns hardware only; codecs, files and the shared worker are documented
in [native RFID](../rfid/README.md). Its RMT, carrier pause and initialization/stop failure tests
are `tools/highboy/test_rfid_rmt.py` and `tools/power_policy/test_lf_counter.py`.
The runners use the production GPIO map. `boot_controls` executes the LF
portion of kernel startup and the production boot-map functions with GPIO
and timer failures. `shutdown_before_update` and `diagnostic_interlock`
exercise shutdown before activation, while paused, during long measurements
and during the load test. `shutdown_pending` checks refusal on open RMT
channels and retries failed close. `idle_routes` injects each latch, pull
and direction failure and verifies that both pads get a restoration attempt.
The counter fixture models output-only reads, stale latches, either pad
held high, failed input enable and restoration of the normal route. It
calls the installed GPIO handler for each synthetic edge. It races one callback against shutdown on a second host thread,
injects delayed callbacks while disarmed and verifies that failed setup
does not retain a caller's buffer. `control_shutdown` injects a second
thread's stop during initialization, idle checks, activation, measurement,
load routing, failed cleanup and teardown. It also simulates a competing
reservation between the two access checks. The next idle stop must succeed
before the test releases ownership.
Physical comparator thresholds, interrupt latency, events pending in
silicon across two windows and the analog power path remain unverified.
