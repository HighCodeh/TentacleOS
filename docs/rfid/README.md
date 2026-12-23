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

# Native LF RFID

The Highboy uses its analog LF antenna stage and P4 GPIO/LEDC/RMT peripherals;
it does not use a YS-RFID2 UART module. This implementation ports protocol behavior
into TentacleOS. The build uses native services and drivers without a Furi runtime.
Hardware measurements remain pending. Offline tests do not establish RF
range, modulation polarity, write reliability or compatibility with a physical reader.

## Architecture and ownership

- `Drivers/lf_rfid`: carrier generation, feedback measurement, bounded sampled
  compatibility reads, DMA/RMT receive, finite queries and load/program modulation.
- `Service/rfid`: protocol codecs, bounded waveform construction, file parsing,
  microSD storage and one asynchronous worker shared by all consumers.
- `Applications/ui/screens/rfid`: presentation, navigation and explicit user actions.
- `Service/console` and `Service/host_link`: adapters over that same worker.
  The C5 serves the WebUI over HTTP. Web, BLE and USB share the P4 handlers.

The UI, console and authenticated Host Link set their client identity inside
the P4. The wire request has no client selector. One worker runs at a time.
Each client has one bounded result slot in PSRAM. A completed result survives
jobs from either other client and a failed attempt to create a new task.
A successful admission replaces the submitting client's previous ticket.
Stop on another completed ticket cannot affect the active worker. Leaving the
screen or disconnecting the host detaches its ticket. An active worker retains
ownership until cleanup succeeds and then discards the detached result.
The [Host Link retirement check](../host_link/README.md#integrated-session-generations-and-asynchronous-ingress)
indicates the previous session ran its disconnect hooks. Releasing a transport
reservation additionally requires the LF worker to finish, including jobs
started from the screen or console. Only the host ticket is detached.

Requests copy the record, source and destination names, drive parameters and
duration at admission. Only the client holding the current Tune ticket can
change its requested carrier parameters while the stage is Reading.
The worker uses `SYS_PRIO_SERVICE_LO`, `SYS_CORE_RADIO`, a 6144-byte internal
stack and a no-sleep reference. Only radio jobs reserve the frontend. A ticket
identifies one operation and its owner. Opening the menu checks storage.
The catalog, file operations, record details and memory plans leave the antenna idle.

States are Starting, Reading/Emulating/Writing/Verifying, Stopping and a terminal
Completed/Cancelled/Failed. Start acknowledges admission, not completion.
Stop requests cancellation; a failed stop retains DMA buffers, hardware ownership
and the power lease until checked cleanup succeeds. The worker retries cleanup
once per second; explicit Stop also requests a retry. No write is replayed after
an uncertain transmit result. Closing a consumer cancels its operation; reopening
cannot bypass retained cleanup. A completed file mutation remains completed even
if cancellation arrives after it. Once the worker publishes Stopping, Stop
only expedites cleanup. It preserves successful and failed readback results.
Deadlines are checked again after channel creation, before field activation
or submission and before starting verification. The received pulse count
includes the pulse that completed decoding.

After the charger acknowledges the final power-off command, the
[power policy](../power_manager/README.md#v203-shutdown-and-c5-recovery) calls
`rfid_service_shutdown()`. It closes admission until reboot, including file
jobs and new [LF claims](../rf_frontend/README.md#native-lf-rfid), even when
USB keeps the final screen powered. It requests cancellation during creation
or execution and leaves cleanup to the owning task. A terminal result and
a result already in Stopping keep their original outcome. Status, Stop and
detach remain available for the lifetime of the ticket and its connection.
The [LF driver](../lf_rfid/README.md) checks the final shutdown flag before
reactivating a paused carrier and submitting further work on open RMT
channels. The manual counter and load test check between waits of up to
100 ms. An in-flight SDK call still needs checked cleanup. Once any
reserved worker has finished, the power task checks both digital controls
low, including after an incomplete initialization. A high level or a failed
read prevents confirmation and keeps the existing retry path active.
New LF initialization is refused during final power-off.

A manual field can coexist with a file job. Shutdown also requests checked
field-off in that case. `ESP_ERR_NOT_FINISHED` means a job, a driver call or
a reservation still needs to finish. The existing power timer retries
pending cleanup at one-second intervals. The [USB shutdown screen](../ui/README.md#companion-power-off-handoff)
waits for LF cleanup and card unmount before asking for cable removal. Leaving a screen or sleeping does not set this
permanent shutdown state.

Large allocations use explicit PSRAM capabilities without an internal-RAM
fallback. RX uses an 8 KiB DMA area plus a bounded eight-block queue (64 KiB).
TX symbols are capped at 64 KiB; protocol waveforms at 32768 pulses. Decoder
contexts are bounded to 32 KiB. Encoding yields and checks cancellation every
128 iterations. Queue overflow stops with an error instead of decoding missing
pulses as valid data. Actual stack high-water marks, memory headroom, DMA/cache
behavior and watchdog responsiveness still require hardware measurement.

## Hardware routing

See the canonical [LF driver document](../lf_rfid/README.md) for GPIO routing,
RMT timing, schematic evidence and outstanding electrical validation.

## Reader phases and field diagnostics

The automatic reader starts with ASK and changes profile after two seconds of
acquisition. Fixed PSK restarts PSK on the same cycle. Fixed ASK and a specific
protocol stay on the requested profile. The worker turns off the field for 50 ms
between cycles. For requests of at least 2450 ms, each start allows 450 ms of
settling before enabling RMT reception. Shorter reads omit settling. Setup,
settling and profile changes all count toward the original deadline. Stop and
timeout are checked during those waits. Signal analysis and write verification
keep their separate budgets.

The live read snapshot reports ASK or PSK, automatic selection, a signal hint
and a candidate awaiting repeat confirmations. The hint uses 64 high/low pairs
and a high fraction strictly between 20% and 80%. Phase changes reset the hint
and decoder. Only a completed read publishes a record.

The service retains an activity summary per read ticket. The original
eight-byte wire summary remains available. It counts
successfully started ASK and PSK phases, transitions into signal presence
and phases with a pending or immediately confirmed candidate. It remembers
the last receiver mode. A continuous signal counts once per phase. A new
positive window after a negative one counts again, even when both edges
occur between polls. A candidate counts at most once per phase. These are
progress indicators. They do not count distinct tags. Current flags clear
outside Reading. Totals remain available through shutdown, timeout and
cancellation until the result is replaced or detached.

The [P4 LED](../led/README.md#p4-ownership-and-feedback) uses the configured
info color for reading, signal and confirmation. Pulse widths are 10, 30
and 60 ms in each 100 ms period. The reader publishes changes in the
current state after each batch, regardless of the client. A transient
event that ends in the same batch remains in history without extending
the LED pulse. Leaving a phase clears the LF indication before radio
cleanup. These phase indications apply only to Read.

Write and Emulate have a separate 50 ms pulse in each 100 ms period.
It indicates ownership from initialized preparation until radio close,
including verification and any failed shutdown. The worker controls this
indication across navigation and disconnection. It cannot certify RF output
or readback. A later failure to release the power lease keeps the ticket
active but does not restart that pulse.

Each ticket also retains a lifetime event count and the last eight events
in the order observed by the worker. They record receiver starts, signal and
confirmation starts and ends, and successful completion. A phase ending
closes any pending confirmation first and then any pending signal. A
confirmation can begin and end together in the same batch. Completion is
recorded only after resource release. Entries have no timestamps, protocol
identifiers, signal timings or data values. A gap before the first retained
event is visible from its ordinal. Older events cannot be reconstructed
from the totals. See the [optional Read POLL format](../host_link/rf-commands.md#asynchronous-native-lf-rfid).

**Detect external field** keeps drive and load low. **Tune carrier** activates
a user-selected field only on Start. Both use the [feedback counter](../lf_rfid/README.md)
in 100 ms windows with one service reservation for the job. A duration must be
a multiple of 100 ms from 100 to 120000 ms. Screen and browser defaults are
5 s for detection and 15 s for tuning. The last complete sample contains CL
frequency, DA edge count and an in-band flag. Passive detection uses
80000–200000 Hz inclusive, matching the reference detector. The synchronous
`rfid listen` command uses the same passive limits. Active feedback
uses 62500–140000 Hz inclusive. The P4 accumulates PCNT overflows and uses
elapsed time to calculate frequency. The report adds total windows and
in-band windows. These measurements retain only aggregate field statistics.

The driver samples both idle controls before and after each passive window,
before starting a new LEDC field and when pausing and resuming Tune.
If the final check fails, the driver discards that window. The worker checks for cancellation and timeout
again after the initial Tune precheck and after each pause. A high GPIO2 or
GPIO11 ends the operation with `LF_RFID_ERR_OUTPUT_HIGH`. After cleanup,
the screen, UART and browser show which pins to check. A failed job has no
final report. The [Host Link status](../host_link/rf-commands.md#asynchronous-native-lf-rfid)
may retain an earlier complete sample. No client restarts the job automatically.

The [timer preview](../../firmware_p4/components/Service/rfid/rfid_timing.c)
converts between the requested frequency and duty and the P4 timer settings.
It runs in the caller without acquiring the frontend, changing a job or
touching registers. The Q8 divider is the timer divisor multiplied by 256.
For this 80 MHz source and 256-tick period, a divider of 640 and 128 high
ticks select 125000 Hz at 50% duty. The native editor and UART share
`rfid_timing_format`. WebUI uses `formatRfidTimer` with the same two counts
from the validated [TIMER response](../host_link/rf-commands.md#asynchronous-native-lf-rfid).
Both calculate `80000000 / divider_q8` Hz and `100 × high_ticks / 256` percent
to four decimal places, rounding exact halves to even. Only the estimates
use this precision. They describe the ideal clock model.

For example, counts 641 and 129 display 124804.9922 Hz and 50.3906%.
The corresponding integer estimates remain 124805 Hz and 504 thousandths.
At the upper frequency limit the model displays 140105.0788 Hz for a
divider of 571. The legal request stays at 140000 Hz. See the
[driver model](../lf_rfid/README.md) for rounding and readback.

Tune accepts 62500–140000 Hz and 100–900 thousandths duty. A change updates the
desired pair. Between complete samples the worker [pauses the channel](../lf_rfid/README.md),
checks that both outputs are low and the measurement is stopped, then checks
the deadline and cancellation before resuming. The LF claim and reservation
stay with the same worker. The worker selects each window's target under
the same lock that accepts an adjustment. `adjustment_window` is zero
initially. On acceptance it identifies the first window that can use the
new setting. If window 2 is in progress, a change can first be confirmed
by window 3. Intermediate changes can coalesce. A matching pair on an
earlier window never confirms a new request. Once the worker has selected
the final window, it refuses further changes. If the deadline expires before
an accepted change can be sampled, the report includes
`Last adjustment not sampled` alongside the timer frequency and duty for the
last complete window. The report appears only after cleanup.
The native UI, UART and opted-in Tune POLL also expose the latest completed
sample's LEDC values during tuning. The [driver](../lf_rfid/README.md) checks
the frequency before enabling the output and rounds duty to the nearest
tick of a 256-tick period. The driver, worker and WebUI allow a frequency
difference of `ceil(requested_hz / 1000)` Hz. A paused timer with an unchanged
frequency must retain its previous reading. The timer duty must match the
rounded value for the selected tick count. The worker checks the requested
frequency, sample duration, active state, presence flag and timer values
before publishing a Tune window. Passive detection uses its own frequency
band and requires zero timer values. An inconsistent sample fails the job
with `ESP_ERR_INVALID_RESPONSE`. It cannot replace a previous sample, confirm
a change or produce a success report. The native UI, UART and Host Link
also validate samples before displaying or forwarding them. Only CL frequency
is measured by the counter. The actual coil duty remains unverified.
Cancellation may wait for the current counter window. Any retained cleanup stays visible and blocks
another user of the frontend.

## Protocol catalog and tag targets

The stable catalog contains 26 entries, in this ID order:

| IDs | Names |
| --- | --- |
| 0–3 | EM4100, EM4100/32, EM4100/16, Electra |
| 4–7 | H10301, Idteck, Indala26, Indala224 |
| 8–11 | IoProxXSF, AWID, FDX-A, FDX-B |
| 12–15 | HIDProx, HIDExt, Pyramid, Viking |
| 16–19 | Jablotron, Paradox, PAC/Stanley, Keri |
| 20–25 | Gallagher, Nexwatch, Radio Key, GProxII, Noralsy, InstaFob |

Each has a decoder, repeated-frame confirmation and an encoder. The catalog
reports exact raw-data length and ASK/PSK acquisition mode. Manual input is the
protocol's complete raw representation, not a facility-code/card-number editor;
protocol-specific framing and reserved fields must be valid. Prefer captured or
compatible `.rfid` data. A matching byte length alone does not establish that
arbitrary data describes a valid physical credential.

All 26 have T5577 programming plans. EM4305 plans exist for EM4100 (all three
rates), Electra, FDX-B, Gallagher, GProxII, Jablotron, Radio Key and Viking.
Other EM4305 combinations explicitly return unsupported before transmission.
Programming targets unlocked blank tags, never password bypass or lock changes.
T5577 writes data blocks before configuration block 0. EM4305 writes data words
before configuration word 4. The worker validates the plan again at the
waveform boundary. It rejects T5577 password, answer-on-request and one-time
programming flags, masked or inconsistent block ranges and EM4305 plans outside
the contiguous configuration and data range (4 through the selected last word,
at most 13). EM4305 plans also require a supported rate, Manchester or biphase
and clear protection and special mode flags. These checks apply to the plan.
They cannot tell whether a physical tag is blank or writable. A single
programming waveform is followed by decoding and exact raw-record comparison;
only a match reports completion. Stop cannot undo blocks already transmitted.
A timeout or mismatching record is an error, not a successful write.

These are implemented software capabilities, not a claim of full Flipper device
parity: electrical acceptance, physical tag/reader coverage and password-protected
tag operations are outside these implemented targets. FDX-B carrier tuning and
LF analog bandwidth also need verification against the actual antenna assembly.

## Native navigation

`Coverflow > RFID` offers Read, Saved on microSD, Add manually and Extra actions.
A long press on the Coverflow entry toggles its Home shortcut. The pin stores
a screen ID only. Both launch the menu with the antenna idle. Once the menu
and refresh timer are ready, one Prepare request checks the microSD library.
The worker performs all storage I/O. Success leaves the menu in place.
A warning describes a busy worker, unavailable card or failed check. Back
detaches the ticket even during cleanup. A selection made while the check
is still running asks the user to retry and is never queued. Returning to
the main list inside the same visit does not repeat the check. Files skips
Prepare and submits Load for a record or RawAnalyze for a RAW file.

- In Read and Add manually, select the first row to browse all 26 protocols
  by manufacturer and name. The two pages use 13 protocols each. Left/Right
  or the last row changes page. OK or touch selects an item. Back cancels.
  The first row of the editor also accepts Left/Right as direct shortcuts.
  Add manually asks before clearing a draft on a change. Keep is the default.
  Returning to the RFID home menu retires the completed ticket, clears
  record data and resets Read to Automatic. Add manually remembers its own
  protocol during the current visit. Only Read offers Automatic.
- In Read, Start begins acquisition.
  Live activity shows the phase, pulse and signal counts, and errors. OK or
  Back requests Stop. The activity stays visible until cleanup completes.
  Up or a tap on the activity card selects the latest Read event. Down starts
  at the oldest retained event. Move past either end to restore the original
  view. Stop and Back remain available. A stage change or expiry of the
  selected entry also restores the normal view. The result retains the
  history while reviewing the local copy. Cleanup messages take precedence.
  A timeout or cancellation shows signal and candidate totals.
- A successful read shows its family, protocol, stored length, short format
  description, phase counts, signal starts and candidate count. More, OK or Right opens RFID record.
  Back from an unsaved read's actions restores this summary, even after
  a details or memory report. The counts describe the original reading.
  A local change labels the summary Edited record. Retry or Left requests
  another read with the original selector. Back from the summary requests
  exit to the RFID menu. Both destructive choices default to Keep. A refused
  retry leaves the result intact. Explicit discard detaches the completed
  ticket and clears local copies. The physical Left shortcut works even if the
  additional touch button cannot be allocated.
- Extra actions selects ASK-only or PSK-only reading, signal analysis or signal
  analysis with a new microSD report. Manual selection fixes the receiver profile
  and filters the catalog by the reference mode flags. EM4100 belongs to both.
  Automatic reading shows ASK 1/2 or PSK 2/2, signal and confirmation progress.
- Extra actions > Analyze RAW file opens a separate picker for read-only
  [RAW statistics](#raw-file-statistics). Select a file, then Continue to
  view the report. Back returns to that row. Back in a folder goes up one
  level and Back at the root returns to Extra actions. Stop cancels a pending
  scan or analysis. Right or a long press opens [file actions](#organize-files)
  for that library file. The Saved list and editor only handle records.
- Extra actions > Browse archive lists files under [`/sdcard/lfrfid`](#archive-on-microsd).
  It opens reports without changing the selected library file.
- Extra actions also offers Detect external field and Tune carrier. Entering
  the tuning editor leaves RF off. Left/Right changes the selected value.
  Tap step chooses coarse or fine increments and the direction of OK/touch.
  Coarse changes are 500 Hz or one percentage point. Fine changes are 1 Hz
  or 0.1 percentage point. On Divider Q8 and High ticks, coarse changes
  ten counts and fine changes one. An increased divider lowers frequency.
  The editor preserves the other target and stops at the bounds. Est. Hz
  and Est. duty show four decimal places before and during a job. Start field
  begins the 15 s job. Stop tuning or
  Back requests shutdown. The first row shows measured Hz during sampling.
  Set Hz and Set duty reflect the last accepted pair observed in a sample.
  Timer Hz and Timer duty show LEDC register values for that same window.
  Pending stays visible until a qualifying window matches both settings.
  A completion or cancellation before that window shows a warning.
  The editor, measured CL, data edges and sample count remain separate.
- Extra actions also offers Read EM4305 config. Starting this action activates
  the field for a single read of public settings. A failure leaves the protection
  state unknown. It never starts automatically on entry.
- Add manually and Record both offer Memory plan. Choosing a catalog protocol
  is sufficient. The plan works with an empty data editor and uses no RF.
- Record offers the complete data, details, editing, emulation, blank-tag
  programming and a new microSD save. An unsaved read asks before discard or
  retry. Retry retains the original reader selection. An edit of an unsaved
  record changes only the local copy. A saved record also offers Rename and
  Delete. Record details shows the short description and scrolls it on
  focus. Editing the record recomputes the description. The first row
  shows the saved filename and protocol. The focused
  filename scrolls when needed. In the details report for a saved record,
  the relative path and protocol label share the first row. OK or a tap
  opens the bytes already in the editor. Back returns to the record.
  Edit and Delete confirmations identify
  the relative path and protocol and start on Cancel. A missing protocol
  label prevents the confirmation from opening. Delete includes the maker
  when known and up to seven bytes from the open file, with an ellipsis
  for longer records. The filename editor accepts a stem and adds the
  extension shown in its title. On the final Record row, OK or Left/Right
  cycles Name style. Save to microSD proposes an editable stem in that
  style. The displayed name and data change only
  on successful storage completion. If the name is taken, OK or Edit name
  reopens the typed stem. Back keeps the original record. Neither navigation
  repeats the request.
  In the WebUI, Browse or Find in library refreshes the listing after a mutation.
- Continue opens a completed report. Up/Down scroll and Back restores the
  selection in Add manually, Record or Extra actions. Opening details uses no RF.
- Write: choose T5577/EM4305, then confirm (Cancel is the default). The
  activity distinguishes an unsupported target, timeout, readback mismatch
  and loss of status. Only an inactive Done ticket with a submitted write
  and a record matching the editor can trigger verified feedback. The
  original record stays in the editor after a mismatch. The screen keeps
  the warning visible if the outcome is unknown.
- Selecting a saved file loads it without transmission and opens Record
  on success. Back restores the previous list selection. After a failed
  or cancelled load, OK returns to the same list and Back returns to the
  RFID menu with Saved files selected. A manual record returns to its editor.
- After a confirmed Save, Rename, Edit or Delete, the native success screen
  returns to the library on Back or after 1.5 seconds. For Save, Rename
  and Edit the worker looks up the confirmed basename. The screen focuses
  its current row, even on a later page. A missing file or a folder now
  bearing its name never substitutes a different selection. A verified write
  returns to the same filename lookup for a saved record or to record review
  otherwise.
  When launched from Files, the library destination is Files. OK before the
  timeout reviews the saved record, returns to write target selection or
  opens the library after deletion. A successful automatic refresh opens
  the page directly. Its failure stays visible. Pending cleanup, failed
  jobs, cancellation and uncertain writes never trigger a timed return.
  The existing refresh timer drives this navigation while the screen is
  active and input is available. Remote clients retain their terminal
  status without a timer or a new request.
- Inside `/sdcard/rfid` and its subfolders, Files opens `.rfid` entries for
  review and `.raw` entries for [read-only statistics](#raw-file-statistics).
  Both extensions and the FatFS library directory ignore case. The mount
  name is case sensitive. Files rejects truncated entries and copies and
  converts the folder and basename before leaving the screen. Neither
  operation uses the antenna. Back from the report, review, cancellation
  or error returns to Files. Deleting a reviewed record also returns there.
  A busy service or missing timer shows a failed activity without a ticket.
- Files also opens the [read-only archive](#archive-on-microsd) under
  `/sdcard/lfrfid`. Record entries open File information directly.
- Leaving the app releases the refresh timer and cancels only its own ticket.
  Failed allocation/admission leaves navigation available. Late keyboard callbacks
  cannot mutate a reopened screen.

A folder row opens its contents. Inside a subfolder the first row shows the
relative path. Select it or press Back to go up one level. Return to RFID
exits even if the card disappears. Entering a folder starts on page one.
Returning to a parent lists from the cursor that led into its child. On
success the native screen focuses that child if it is still a folder on
the page. A moved or replaced entry never opens automatically. Review and
the edit and delete confirmations show the relative path, including the file.
Files can share a basename in different folders.

On a populated record or RAW page, choose Find in library and enter the exact name of a
file (including the extension) or child folder. The worker matches UTF-8
bytes in the current folder, including case. The highlighted result stays
closed until selected. The WebUI has its own search field so a lookup
cannot change the filename used for editing or deletion. Leaving the
record search field blank searches for the current filename. The WebUI displays the
page and row starting at one and keeps the editor intact.

The list changes pages only on successful completion. Failure and cancellation
preserve the last confirmed file rows and cursor. If the last page was empty,
a failed refresh replaces the empty message with Library unavailable or Page
unavailable. OK retries the first page. Later pages keep Previous page and
Refresh available. A confirmed deletion removes the
cached row even if the refresh cannot start. Back and OK both return
to the library after a deletion. If a save or rename invalidated the ordering,
an unsuccessful refresh leaves a retry action instead of stale file actions.
A first page with no entries uses the shared empty state. OK refreshes it.
Starting a new manual entry clears the previous bytes. Back from record review
keeps the edited bytes in the manual editor and detaches the saved filename.

The native list supports all 512 pages within the 4096-entry directory scan
limit. Cursor history starts with the first request for a second page or
a search landing beyond page one. After a jump only the current page's
cursor is known. Previous page can locate that cursor, the preceding
page's last name. This avoids a scan for each intervening page. History grows
in PSRAM from 16 slots to at most 512 slots of 64 bytes each per directory
(32 KiB). A child retains its ancestors' page history, up to 32 ancestors
under the folder length limit. Allocation failure preserves the current page
and earlier cursors. A successful return to page one releases the current
history. Going up releases the child's history. Closing the screen releases
all levels. Returning to RFID home also clears the root page and its history.
Screen data refreshes every
100 ms. RF and SD work runs outside LVGL. Both 240×320 and 320×240
use shared theme-aware chrome and controls. Failed saves preserve the identity
of the previously loaded file. Successful saves update it only after completion.

The C5 WebUI groups blank-tag writing, the microSD library, tag diagnostics,
field and carrier, and signal analysis below the editor. Open each section to
reach its controls. Opening the web dialog only reads the catalog.
Under microSD library, **Check or create /sdcard/rfid** explicitly requests
Prepare. The current folder, editor and file selection are preserved.
The form and report scroll independently. Status, Stop and Close stay
in the footer during a job. On completion, **Full report** expands the
result in place. Scroll the report with the keyboard, touch or wheel.
**Back to editor** or Escape restores the editor, its scroll position
and the current file selection. Opening or leaving this view sends no
request. A pending discard decision uses the same
space and starts with Keep result. If a submitted write is unverified
or the outcome is unknown, the status region scrolls back to the warning
before showing the detailed reason. A failed Stop or Close preserves the
warning and the editor. Keeping a draft after a release acknowledgement
without a final result still shows an unknown outcome.

The WebUI keeps the original selector separate from the detected protocol.
After a details request or local edit, the original activity totals remain
next to the editor when the device supplied them. The file action prompt
shows the current directory and typed name. It shows the last confirmed
protocol only for that path. The prompt is local to this browser session.
It cannot detect a change to the card by another client.
Retry last read, a new read, loading another file, changing protocol or closing
the dialog asks before discarding an unsaved result. The same guard protects
manual data in the browser, including a partially typed byte. Escape dismisses an open
prompt and keeps the result. Close requests release of an outstanding operation
before showing that prompt. Successful Save or Edit clears the unsaved state.
A failed retry or load preserves the editor. Disconnect invalidates pending
choices. After the release check or a disconnect, the workbench clears
the form, report, file list and listeners when it dismisses the dialog.
It also resolves the caller at that point, even if the browser defers the
`close` event. A delayed event cannot retire the next editor. A pending or
failed release keeps the dialog available. Disposing of the session clears
its private write comparison buffer. The session also
clears that copy when a new valid request replaces it or admission ends
without an acknowledged ticket. An acknowledged Stop still permits the final
status check against the original copy. The [terminal](../console/README.md#native-lf-rfid) reports the
accepted selector and timeout for a new explicit scan.

The RFID list, saved record, rename field, edit and delete prompts and country
names use the extended characters of the P4 CP437 profile. The screen chooses
the font from the complete UTF-8 text before ellipsis can hide a trailing
accent. The keyboard preserves existing characters and still offers printable
ASCII for typing. The service, UART and Host Link always receive the original
UTF-8 bytes. This display change adds no filename conversion.

## Record and signal diagnostics

All 26 entries report the catalog family, receiver profiles, stored data
length, encoded frame length and number of confirmations. Stored bits count
all bytes in the record, including any padding. Frame bits describe one
encoded unit without repetitions or its sequence terminator. Format width
can differ from both. The receiver profile indicates which catalog filters
include this entry. A dual-profile result does not identify the acquisition
mode that produced the record. The PAC/Stanley family label uses the protocol
name. The reference leaves the manufacturer unspecified.

The P4 derives a summary of 1–39 printable ASCII bytes from the record in
memory. It adds no fields to the microSD file. `rfid_protocol_brief` keeps
the original description without identifiers, including the variant, year
or mode for formats that support those fields. POLL v3 and v4 use that API.

`rfid_protocol_display_summary` supplies the screen, UART, POLL v7 and Load v9.
FDX-A includes the displayed ID and parity status. FDX-B includes the numeric country
code, twelve-digit national number, both ISO abbreviations and available
temperature, for example `076-000000000001 BR/BRA 23.44C/74.20F`.
`No ISO` means the numeric code has no matching country entry. When the
temperature has a question mark the summary shortens this label to `N/A`.
The detailed report includes the full name when available. The FDX-B
number matches Details regardless of the animal flag. Check `Animal` in
Details for its value. POLL v5 retains `rfid_protocol_summary`, which
omits the number when this flag is clear. Other protocols retain their
previous descriptions, without card numbers.

Under Calculated layout the worker reports the T5577 block count, coding and
rate and the supported EM4305 word count for the supplied record. Unsupported
EM4305 layouts are labelled explicitly. These figures describe possible layouts.
The separate Memory plan and Read EM4305 config operations are described
[below](#memory-plan-and-public-configuration).

FDX-A shows the ID and parity status. FDX-B reports its numeric country code,
ISO alpha-2 and alpha-3 codes, country name and an ID in the form
`076-000000000001` (at least three country digits and twelve national digits).
It also reports the
animal flag, additional block, visual digit, replacement, user, RUDI and reserved
fields. The P4 checks the temperature code's parity and three reserved bits
independently of the additional block flag. Invalid codes
show `Unavailable`. Valid codes are displayed in Celsius and Fahrenheit.
When the flag is clear, a trailing `?` in the summary and `Temp code` beside
`Extra data  No` in the details identify an unconfirmed value. For example,
`076-000000000001 BR/BRA 23.44C/74.20F?` is the encoded value in a record
that declares no additional block. The legacy v3 and v4 descriptions keep
`Unavailable` in this case. Other reports include the following fields
when the record format permits them.

| Record | Additional details |
| --- | --- |
| EM4100 variants, Electra | Nominal variant or stored epilogue length |
| H10301 | Format |
| Indala26, HIDExt, Paradox | Format and zero-padding check |
| Indala224 | Variant and differential phase prefix check |
| HIDProx | Format width inferred from the header or Unknown, plus padding check |
| AWID | Supported width (26, 34, 36, 37 or 50 bits) or Unknown, padding check and odd-parity frame label |
| Pyramid | 26-bit format or Unknown and CRC-8 frame label |
| IoProxXSF | Version and checksum frame label |
| Radio Key | RKKTH or RKKT 26/32-bit, with the corresponding frame length |
| Idteck, InstaFob | Stored header matches or differs from the expected format |
| Noralsy | Year with the reference century boundary, header and separate body and frame XOR checks. Invalid decimal digits give Unknown |
| Nexwatch | Mode, reserved byte and stored parity check |
| Keri | Payload length and start bit check. The extended-rate plan reports RF/32 |
| GProxII | Framed length, header and zero marker checks |
| Viking, Jablotron, PAC/Stanley, Gallagher | Type of integrity check in the frame |

A frame check label names a format property. Only checks that can be
evaluated on the stored representation report a result. A matching header
cannot establish authenticity. The report does not extract access credentials
or derive proprietary card and facility numbers. Unknown variants stay
explicitly unclassified. The native UI, terminal and authenticated clients
consume the same bounded report without issuing RF commands.

The [P4 country table](../../firmware_p4/components/Service/rfid/protocols/rfid_country.h)
uses all 249 assignments from the reference application's
`resources/lfrfid/assets/iso3166.lfrfid`. Each numeric index selects one
read-only label. For example, `Country  076  BR/BRA Brazil` fits both
abbreviations and the name on the same row. The menu scrolls long labels.
Unassigned values retain the numeric code with an Unknown label. No SD
lookup or country database in the clients is needed.

Signal analysis uses the existing RMT receiver with a two-second default budget.
It reports observed pulse counts by level and minimum, mean and maximum duration
in microseconds. It includes separate high and low means and counts widths
below 128 µs, from 128 through 511 µs and at least 512 µs. High time is the
fraction of the sum of observed pulse durations spent high, rounded to 0.1%.
Idle time, setup and the carrier duty setting are excluded. Empty and
single-level observations are marked explicitly. The optional
report is a new UTF-8 `.txt` file under `/sdcard/rfid`. The worker checks its
basename and the destination under a short storage lease before reserving the
radio. An occupied path, busy card or failed lookup stops the job with no LF
output. A missing library root is valid. The worker releases storage during
acquisition. It stops the radio, checks the destination again and uses exclusive
creation. A file created in the meantime is preserved. Only a successful write,
sync and close confirm a saved report. On a name conflict, **Edit name** restores
the stem and keeps the receiver mode. Back returns to Extra actions. Submitting
a new name starts a fresh measurement. This diagnostic omits pulse ordering.
RAW capture/replay and authenticated EM4305 memory access are separate
operations described below; signal analysis itself never stores individual
pulses or accepts a password.

## Search library

Extra actions > Search library finds visible `.rfid` and `.raw` files
under `/sdcard/rfid`, including subfolders. Enter 1–63 UTF-8 bytes of
the basename. The search includes the suffix, ignores ASCII case and
matches other characters exactly. Separators, wildcards and FAT-reserved
characters are invalid. Folder visibility and path limits match the
folder-aware browser. Hidden folders and folders named `assets` are skipped.

A result identifies both the file and its parent. Select the first row
in File actions to inspect its metadata. Show in folder highlights the file
in Saved on microSD or the RAW browser without reading its contents.
A file replaced by a same-named folder cannot redirect the shortcut.
Analyze RAW file opens the statistics for a RAW result. Back from a
report restores the selected match. A new
search or page replaces the previous one only after a valid result.

The worker scans at most 4,096 directory entries across the entire tree,
including skipped entries. It keeps one directory open and queues only
relative folders in PSRAM. The temporary results page occupies 514 bytes.
Each pending folder requires 68 bytes on the P4 before allocator overhead.
The worker checks for cancellation between reads and yields after every
64 checks. A failure or cancellation releases pending folders, the page and
the storage lease. An oversized tree fails without a partial result.

Each page holds up to four matches in UTF-8 byte order by folder, then
basename. The last pair is the next page's exclusive cursor. The native
screen keeps one cursor in PSRAM per previous page until returning to
Extra actions or opening the containing folder. Each request walks the
current directory tree again. Refresh with a new search after changes.
The browser's Search RFID files panel and the terminal's `rfid search`
use the same [operation](../host_link/rf-commands.md#asynchronous-native-lf-rfid).

## Organize files

Extra actions > New folder creates a single directory under the RFID
library. Enter its path relative to `/sdcard/rfid`, such as `Lab/Archive`.
The parent must exist. The P4 checks the resulting directory before
confirming success. Prepare the library first if the root is missing.

In either browser, press Right on a file or hold its row to open File
actions. Library search results and favorites open the same menu. Move to folder keeps the
basename and requires an existing, different destination. Enter `/` for
the library root. Review the file, source and destination before selecting
Confirm move. Cancel is selected initially. Back also cancels the review.
Rename file takes a new basename including its extension. Delete file
permanently removes the selected file and its favorite. Each action
shows the source name and folder, starts on Cancel and requires a separate
confirmation. These actions work on regular files even when the record
or RAW format cannot be opened. The file type cannot change. A successful
change refreshes the source folder or returns from search or favorites
to Extra actions. A refusal leaves the original selection intact.

The WebUI's Organize files panel accepts a relative path directly or via
Move to folder in a file list. Changing the paths clears confirmation.
Choose Rename file or Delete file above a list and select a file to review
its full path. A new selection or a change to the proposed name clears
confirmation. The editor draft stays intact. The [console](../console/README.md)
exposes `mkdir`, `move`, `rename`, `delete`, `raw_rename` and `raw_delete`
under `rfid`. All clients use the [same jobs](../host_link/rf-commands.md#asynchronous-native-lf-rfid)
as the screen. Check the library and favorites before repeating an
unconfirmed change.

`rfid_file_create_folder()` and `rfid_file_move()` reject hidden paths,
reserved `assets` components in any ASCII case and occupied destinations.
A folder path and a direct filename each allow up to 63 UTF-8 bytes.
Move accepts regular `.rfid` and `.raw` files. It checks both parent
paths and uses a rename under one storage lease, without reading or
changing the contents. `rfid_file_raw_rename()` and `rfid_file_raw_delete()`
accept only direct RAW names. A rename rejects a destination equal to
the source under the card's [CP437 case rules](#favorites) and never
replaces another file.
All three changes update [favorites](#favorites) under the same lease.
No radio resources are requested. Stop can race
with completion once the filesystem call begins. The terminal state
determines the outcome.

## Favorites

Choose Add to favorites in File actions from a search or either file
browser. Extra actions > Favorites shows the card's ordered list. Pages
hold up to four entries. A file keeps its parent path, so equal basenames
in different folders remain distinct. Select a favorite for file information,
its containing folder or RAW statistics, moving, renaming or deleting
the file, reordering, or removing the shortcut.
Move up and Move down exchange neighbors, including across page boundaries.
Remove favorite keeps the original file and selects the next available row.

The [WebUI](../host_link/webui-acceptance.md) offers the same actions in
Favorites and the selectors above the file lists. Use `rfid favorites [PAGE]`
on the [terminal](../console/README.md). The [Host Link contract](../host_link/rf-commands.md#asynchronous-native-lf-rfid)
uses the same list for authenticated USB, BLE and browser sessions.

The P4 stores up to 32 relative paths in `/sdcard/rfid/.favorites`. The
UTF-8 file starts with `Highboy RFID favorites 1` and uses LF after the
header and each path. Only paths and their order are persisted. Favorite
identity, same-folder moves and RAW rename checks ignore ASCII case
and the ten additional case pairs in the card's CP437 alphabet
(`ÄÅÆÇÉÑÖÜΣΦ` and `äåæçéñöüσφ`). Different accents remain distinct.
Search and exact page lookup keep their own matching rules.

Adding a favorite checks the regular file and reads its parent directory
under the same storage lease. The worker uses the basename returned by
the card so that Show in folder can find the exact row. For example,
pinning `CAFÉ.RFID` selects `Café.rfid` if that is its stored name.
Pinning again corrects a stale case variant without changing its position.
The lookup checks at most 4,096 entries and allows cancellation between
reads and before committing the index. A lookup failure or cancellation
leaves the existing index intact. An unavailable file can still be unpinned.
Empty pages beyond the list return a missing-page error.

The worker holds the card lease while checking the index. A temporary PSRAM
workspace holds 32 paths, the text buffer and a count. It is released before
the lease. A missing index is an empty list. Writes use a new exclusive
`.favorites.tmp` file with checked write, sync and close. Updating an
existing index preserves `.favorites.bak` until the replacement is in place.
The RFID rename, move and delete operations update the selected path or
remove it. They retain the previous index for rollback until the file
operation succeeds. An invalid index prevents those changes. Paths changed
outside this service may require removing and adding the favorite again.

The file and index are separate filesystem operations. After interrupted
power or a failed restore, check the file paths, index and recovery copies
before making further changes. The worker refuses to overwrite a leftover
backup or temporary file. A missing index with either recovery copy present
is reported as an index error.

## File information

In Saved on microSD or Analyze RAW file, highlight a file and press Right
or hold its row. Select File information, then Continue to open the report.
Back returns to File actions. Back again restores the original page and selection. In the browser choose Show file information above
either file list, then select a file. The terminal uses
`rfid [folder PATH] file_info NAME` followed by `rfid job`.

If opening a record, updating it or analyzing a RAW file fails because
of its format or size, press Left or tap **File info** on the result.
OK returns without inspecting the file. The browser offers **File
information** with the failed path and the terminal prints the matching
command. This is a separate storage request for the original path. It
does not repeat the failed operation or replace the editor.

The P4 checks a regular file under the storage lease. The client displays
the selected path alongside the byte size and local modification time.
An absent timestamp displays Unavailable. For a record the worker validates
the file and reports the catalog name. A version 1 I40134 envelope with
three well-formed data bytes is converted in memory to an Indala26 record
(the fourth byte is zero padding) and can be loaded, edited and saved as a
normal `.rfid` record. Inspection identifies the conversion as **I40134
converted to Indala26**. A nonempty data field of the wrong length is marked
**Invalid length**, even if it exceeds the 32-byte record buffer. Inspection
checks the complete field within the 512-byte file limit without filling the
record buffer. A bad hex token, empty field or repeated field makes the file
**Malformed**. Unknown protocols, unsupported versions and malformed records
have separate labels.

**Line** counts from one and includes blank lines and comments. A missing
field has no line. For a length error the line refers to the payload,
even when it precedes the protocol name. **Stored** and **Expected** count
bytes. A complete recognized file shows its version and stored length.

For RAW files, **Offset** counts bytes from zero at the start of the
invalid header field or the first missing byte in a short header.
Only the 20-byte header is checked. A recognized header shows its carrier,
duty and maximum block length. **Body** shows Missing for a header alone,
Too short when fewer than six bytes follow, and Not checked otherwise.
Use Analyze file to check the blocks. Empty and oversized files are
identified without opening them.
The report carries no record bytes, sample data or unrecognized type text.
Storage, memory and read or close errors fail the job. The worker never
activates the antenna, writes the file or replaces the current draft.

## Archive on microSD

Use **Extra actions > Browse archive** on the Highboy to list the
`.rfid` and `.raw` files in `/sdcard/lfrfid` and its subfolders.
Choose **New search** to filter by part of a filename. In the WebUI,
expand **Search RFID files** and select **Browse archive**. Leave the
name blank to see all entries or enter a filter first. Both interfaces
use the [same four-result pages and scan limit](#search-library) as the
library. You can reach files beyond the first 96 entries shown by Files
on the Highboy. A missing archive and an empty search have distinct results.
If the WebUI Files page cannot display a name within its 255-byte UTF-8
limit, use Browse archive to reach other supported filenames on that card.

Select a result to see **File information**. For a RAW file you can also
choose **Analyze RAW file**. Back on the Highboy restores the file menu
and then the selected match. The WebUI keeps the last confirmed page
and the editor contents while you inspect a result. A failed or cancelled
search leaves that page in place.

You can also open **Files** on the Highboy or in the WebUI and select a file under
`/sdcard/lfrfid`. Use **RFID info** for a record or **RAW statistics** for
a RAW file in the browser. On the device select the file, then **Continue**.
The report identifies the archive and the relative path. If analysis
detects invalid RAW data, **File information** checks the header in the
same directory. Back returns to Files.

This works on a card without a library. The RFID service neither creates
`/sdcard/rfid` nor imports or changes the archive. Reports contain no
record data or individual pulses. Library search, the library picker and
favorites exclude archive entries. RFID never falls back to a file with
the same name in the other directory. The usual [folder and name limits](#persistent-files)
apply. Hidden components and any case variant of the reserved `assets`
folder are excluded. The mount name is case sensitive. The archive
directory and extensions follow FatFS case rules. The normal boot process
can still [prepare the default library](../storage_api/README.md#default-directory-structure)
on mounted media. It does not create the archive.

## RAW file statistics

Analyze RAW file reads a single existing LF RAW v1 file in `/sdcard/rfid`
or a subfolder. Browse archive and Files can also inspect a RAW file
in the [separate archive](#archive-on-microsd).
Names ending in `.raw` are matched without regard to
extension case, including `.ask.raw` and `.psk.raw`. The extension selects
the picker. The report uses the header values. It never starts the radio,
creates a record, or writes to the card. The folder and pagination rules
match the [record library](#persistent-files). A regular RAW file cannot
appear in the record picker or be a target for record mutations. Separate
[file actions](#organize-files) can move, rename or delete a RAW file in
the library.

For a name ending in `.ask.raw` or `.psk.raw`, choose **Analyze ASK + PSK**
from the individual statistics or File information report. This option is
available on the Highboy and in the WebUI, including reports opened from
Files. The P4 derives the other name by replacing the final suffix. Both
regular files must share their stem, folder and root. Matching follows the
card's case rules. The labels describe the filenames. They do not establish
the modulation of the contents.

The worker checks ASK first and PSK second under one storage lease, with
a single open file and one buffer at a time. Each file has its own size
limit, progress and totals. Continue on the Highboy opens both sections.
Back restores the original selection. A missing or damaged part fails
the job without showing the first part as a complete result. For a format
or size failure, **File information** checks the affected part. Stop
cancels the whole request. Neither file is changed.

Carrier and duty are the file's declared settings, rounded to whole Hz
and tenths of a percent. Blocks and Pairs count the file once. Warnings
count zero high times and high times greater than the corresponding period.
Valid high and Valid total sum only valid pairs in microseconds using
64-bit counters. High share divides the two totals and rounds to 0.1%.
It shows Unavailable if no valid periods exist. Individual timings and
protocol data never appear in the result.

The worker checks the regular file and its size under the microSD lease.
It accepts up to 4 MiB, a finite frequency of 1–1000000 Hz, duty strictly
between zero and one and a declared block limit of 1–2048 bytes. Each
nonempty block ends on a complete pair. Unsupported versions, invalid
headers, missing pairs, malformed counters, short reads, unexpected growth
and close errors produce no report. A single 512-byte PSRAM buffer lives
only during parsing. The worker checks cancellation between chunks and
at EOF and yields one tick every 64 chunks. No ordered sample list survives
a chunk. Storage and no-sleep ownership follow the ordinary file job.

The screen and WebUI show the fraction checked and byte counts during
long scans. The worker publishes the first position and advances it every
64 chunks. Positions start at zero. A malformed header or block reports
the affected field, counter byte or first missing byte. A broken pair or
unfinished counter points to the end of its block. Cancellation and I/O
failures clear the progress fields. A failed scan returns no partial totals.
[RawAnalyze and RawPair](../host_link/rf-commands.md#asynchronous-native-lf-rfid)
both support the original four-byte status query. POLL v8 identifies the
current file during a paired analysis.

In the browser, open Signal analysis > Browse RAW files. The folder and
page history are independent of the record library. Enter an exact RAW
filename or child folder and choose Find in library. Show in folder from
Search or Favorites opens this panel and selects File information for
the next click. Select Analyze file to view the path and report.
The editor and draft remain intact.

The WebUI Files page also offers **RFID info** for records and **RAW
statistics** for RAW files in either RFID directory. This read-only view skips
the catalog and editor. **Back to files** or Escape releases a pending job
and returns to the same Files page. A RAW format failure offers **File
information** without repeating the analysis.

### RAW capture and replay

**Capture RAW** and **Replay RAW** are radio operations shared by the native
screen, WebUI, UART and authenticated BLE/USB Host Link. Capture accepts ASK or
PSK and requires a matching `.ask.raw` or `.psk.raw` archive name. It stores
the first complete acquisition in `/sdcard/lfrfid`; replay loads that file and
keeps the LF field active until its deadline or Stop. Admission and completion
are separate, cancellation never replays a stopped job, and a failed save or
uncertain release is reported as unknown rather than success.

The files use Flipper's LF RAW v1 envelope: the 20-byte little-endian header
contains the `LFRI` magic, version, 125 kHz frequency, 50% duty cycle and a
2048-byte block limit, followed by length-prefixed varint pulse-duration
pairs. TentacleOS preserves that layout so a file can be inspected or replayed
by either implementation. The file is not converted into a catalog credential;
RAW capture and replay deliberately retain the sampled waveform.

## Memory plan and public configuration

**Memory plan** takes just a protocol ID. The service computes the same
programming layout used by the selected codec with synthetic input. It
discards the example data. No tag, record bytes or file are needed.

| Target | What the plan describes |
| --- | --- |
| T5577 | Page 0 configuration in block 0 and up to 224 data bits in blocks 1–7. Indala224 and InstaFob occupy block 7, which would conflict with password storage. |
| EM4305 | Configuration in word 4 and up to 288 default-read bits in words 5–13. The plan leaves words 0–3 and 14–15 alone. Sixteen catalog entries have no EM4305 plan. |

Radio Key lists RKKTH and RKKT separately because their sizes differ.
RF/40 needs the 330 pF EM4305 variant. The plan cannot establish the chip
variant or any lock state. See the [EM4205/4305 data sheet, pp. 5–7](https://www.emmicroelectronic.com/sites/default/files/products/datasheets/4205-4305-DS.pdf#page=5)
and [ATA5577C data sheet, pp. 9–15](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-9187-RFID-ATA5577C_Datasheet.pdf#page=9).

**Read EM4305 config** issues one fixed inquiry for unprotected word 4 with
a 250 ms service deadline. The [RMT driver](../lf_rfid/README.md) arms RX
before a finite TX. The decoder tracks candidate states in PSRAM across
batches of up to 256 pulses. It checks the preamble, row and column parity,
stop bit, reserved fields and agreement with the observed rate, modulation
and delayed-ON timing. It considers RF/8, /16, /32, /40 and /64, Manchester
and biphase, either input polarity and a first half hidden by the processing
pause. See [EM Microelectronic, tables 8–12 and figure 14](https://www.emmicroelectronic.com/sites/default/files/products/datasheets/4205-4305-DS.pdf#page=6).

Only one unambiguous reply yields a report. It contains coding, rate, delay
code, last default word (ignored in pigeon mode), reader-first and pigeon
mode flags and whether writes require login. Individual locks remain unknown.
An invalid, protected or missing reply cannot establish protection status.
No address, password, data or file input is accepted. The report has no raw
word, user memory or identifier. The query does not change any settings.

Highboy has no general LF memory browser. Authenticated EM4305 diagnostics are
separate operations: **Read authenticated word** and **Write authenticated
word** accept word 0–15 and a 32-bit password. Both issue an EM4305 login before
the requested command. Writes always read the same word back and report
success only after the returned 32-bit value exactly matches the requested
data. A rejected login, missing reply, timeout or mismatch is an error; the
firmware never claims that a password was bypassed and never changes lock or
special-mode bits implicitly. See the [EM4305 data sheet, login and memory
commands](https://www.emmicroelectronic.com/sites/default/files/products/datasheets/4205-4305-DS-01.pdf#page=10)
and [Validation and delivery](#validation-and-delivery) for the remaining
board checks.

## Persistent files

The filename suggestion service takes a catalog ID and an optional style.
It uses up to 11 canonical name characters and maps spaces and slashes to
underscores. The default Token appends eight random uppercase hexadecimal
digits. Date last and Date first use synchronized local time in
`YYYY-MM-DD_HH,MM,SS` format. Words last and Words first draw an adjective
and noun from two local lists. The service joins the parts with an underscore
and adds `.rfid`. Examples include `Radio_Key_2026-12-21_23,30,00.rfid` and
`Round-wave_Radio_Key.rfid`. The native app and browser dialog each start
with Token. Select Name style before saving on the device or requesting
Suggest in the browser. If the clock is unsynchronized, set it or choose
another style. Suggestions read no record and neither check nor reserve a
path. Save still checks for collisions. Manufacturer labels are display
strings only. The canonical name in the file and the wire protocol ID remain unchanged.

The library root is `/sdcard/rfid`. A file basename and the optional relative
folder are separate UTF-8 fields of up to 63 bytes each. A folder is empty
for the root or consists of existing components separated by `/`. The entire
relative folder, including separators, must fit. Empty components, dot-prefixed
components, leading or trailing spaces, trailing dots, backslashes, control
characters and FAT-reserved punctuation are rejected. A file basename cannot
start with a dot or contain any separator, FAT-reserved punctuation or ASCII
control byte. It must have a stem and a `.rfid` suffix. Extension matching in
the browser is ASCII case insensitive. The original spelling is retained.

The folder-aware browser lists folders and records together in strict UTF-8
byte order. Hidden entries, folders named exactly `assets` and folders
exceeding the size limit are omitted. This picker rule does not prevent
direct access to a named path. A folder named `Assets`, a file named
`assets.rfid` and a folder ending in `.rfid` remain distinguishable.
The original listing returns only files with a lowercase `.rfid` suffix
in the root. The scanner and service use the same visibility rules.

The native interface, UART, Host Link and WebUI check each page against
the folder, list version and exclusive cursor accepted with the ticket.
For `rfid_file_locate` and `rfid_file_locate_raw` the ticket carries the
exact entry. The latter applies the same filter as the RAW browser. The
result includes a zero-based position among visible rows and the exclusive
cursor for the page. The worker validates the requested name at position
modulo eight, strict byte order, folder limits, count and remaining capacity.
The worker keeps eight predecessors and at most eight entries at or after
the requested name during one directory walk. The temporary page uses
588 bytes of PSRAM allocated before the storage lease and freed on every
exit. Locate never creates the library or reads file contents. Missing
entries return `ESP_ERR_NOT_FOUND`. An allocation failure returns
`ESP_ERR_NO_MEM` without opening the directory.
An invalid page cannot replace a confirmed page. The length limits apply
separately to the folder and file. A file can have a 63-byte name in a
63-byte folder even when there is no room to descend further.
The original file APIs keep root semantics. Every operation checks the library root and any existing folder
ancestors under the microSD lease. The [boot setup](../storage_api/README.md#default-directory-structure)
normally provisions both the root and its `assets` directory. If a card is
inserted later or the root was removed, `rfid_file_prepare_library()` checks
the fixed root again. Only a confirmed `ENOENT` allows creation. A regular
file, symlink in the host tests, inconclusive lookup, busy volume or unmounted
card fails without replacing anything. Prepare, Save and report creation
verify the directory after the creation helper returns, including after
`EEXIST`. [New folder](#organize-files) creates one subfolder at a time.
Rename stays in the same folder. Move keeps the same filename. Neither
operation changes a directory name. Signal reports stay at the root.

Each page holds up to eight entries. The exclusive cursor can point into
the previous page, as can the selected folder name. Directory scans count
all entries and stop at 4096 per
directory.
The worker checks for cancellation between directory reads and yields for
one tick every 64 entries. FatFS supplies the file type. Only an unknown
type needs a second lookup. Cancellation closes the directory and releases
the storage lease without publishing a partial page.
A read-only List of a missing root returns an empty first page. A missing subfolder returns an
error and clients keep the confirmed location. On FAT volumes, opening an
ordinary file as a directory produces the same error as a missing directory.
The service checks the path after that error. A file occupying the directory
path, or an inconclusive lookup, fails the job and leaves the path untouched.
The screen, terminal and WebUI point to the microSD path on a storage error
and identify scans exceeding 4096 entries separately.

The [text checks](../../firmware_p4/components/Service/rfid/rfid_text.c)
run before the worker reports success. The first entry must follow the
requested cursor. The rest must be strictly increasing. A folder must fit
under its parent, and a files-only request cannot return a folder. An empty
page cannot advertise more entries. The service rejects an inconsistent
page with `ESP_ERR_INVALID_RESPONSE`. The previous confirmed location and
rows remain available while the user decides whether to retry.

Reports are 1–383 bytes of UTF-8 with LF line breaks. Other ASCII control
bytes, including DEL, are invalid. A saved signal report passes this check
before the storage lease is requested. Native UI, UART and Host Link also
validate the bounded, NUL-terminated result copy before displaying or
serializing any entries or report text. Only completed jobs provide these
results. A malformed result cannot prevent confirmation of release by Stop.

The parser accepts files of 1–512 bytes. Load, edit, rename and delete reject
directories, including empty folders with a `.rfid` suffix. Load and edit
check the size before allocation, detect short or growing reads and reject
a close error even if the returned prefix parses.

Clients and the service exchange UTF-8. The file adapter converts basenames
at the VFS boundary using FatFS's configured table. The P4 OEM profile uses
CP437. A name such as `Café.rfid` round-trips. Characters outside that table
return `ESP_ERR_NOT_SUPPORTED` before admission, even for a signal report.
Use an ASCII name in that case. The UTF-8 path profile passes validated names
through unchanged. The service skips directory entries that cannot round-trip
within the 63-byte UTF-8 limit. It never substitutes another character.
In both RFID directories the native Files screen converts names for display
and retains the original VFS bytes for selection. The P4 [Files handler](../host_link/protocol.md#browser-file-transfers)
returns UTF-8 names to the WebUI and converts incoming paths to the same
code page used by the RFID worker. The Files page keeps its normal file
actions separate from the read-only RFID inspector.
Older files created by passing UTF-8 bytes directly to an OEM VFS may appear
under their actual on-card names. Inspect those names before renaming them.
No automatic migration occurs. The P4 FatFS profile treats names such as
`Café.rfid` and `CAFÉ.rfid` as the same destination. Save and Rename refuse
such collisions. Save and Rename return `RFID_FILE_ERR_NAME_IN_USE`
(`ESP_ERR_NOT_ALLOWED`, `0x10D`) for an occupied destination. Previous
firmware also used `ESP_ERR_INVALID_STATE` for this case. This release
reserves that result for state errors such as an unavailable card or an
invalid library path on these two operations. The collision check runs
in the worker at commit time. It uses exclusive creation for Save and
the destination lookup and filesystem result for Rename. For a named Signal
job, `RFID_FILE_ERR_REPORT_IN_USE` (`0x524601`) identifies a report conflict.
The LF output check can itself return `0x10D`. These two cases require
different action. Recovery files retain their previous error contract. Physical card
handling and display still need verification.

```text
Filetype: Flipper RFID key
Version: 1
Key type: EM4100
Data: 01 02 03 04 05
```

The file-format name is retained for interoperability, not an imported runtime.
The parser accepts comments/blank lines and rejects duplicate/missing/unknown
fields, invalid hex, wrong lengths and oversized files. A complete envelope
with a newer numeric version or unknown protocol returns `ESP_ERR_NOT_SUPPORTED`.
A well-formed historical `I40134` envelope is the compatibility exception:
the loader converts its three data bytes to an Indala26 record in memory, and
inspection reports the conversion instead of treating it as a read-only archive.
Malformed fields, an embedded NUL or invalid data for a known protocol
return `ESP_ERR_INVALID_RESPONSE` when opening the file. A failed Load
publishes no record. Edit rejects an incompatible file before creating
a temporary copy. Both keep the prior selection.
`rfid_file_load_checked` and `rfid_file_edit_checked` can return a reason
and one-based line number from the original read. Blank lines and comments
count. A missing field has no line. The service publishes these details
only on Failed, after cleanup. The screen and WebUI show the issue without
echoing the field value. File info reads the current file separately, so
a replacement on the card can change the report.
Saves use exclusive creation, checked write, fsync and close. Ordinary write failures
remove the newly created partial file. A power loss can still leave a partial
file, which loading rejects. No crash-atomic filesystem guarantee is claimed.
If both basenames match byte for byte, the service reopens and validates
the original. A valid file returns Filename unchanged without rewriting it
or publishing its contents. Any other Rename requires a regular source and
an absent destination, including for case-only changes. Edit checks the
existing record and requires the same protocol. A mismatch identifies the
Key type line and offers File info before any temporary file is created.
For a matching protocol, Edit writes a new, synced
`.rfid.tmp` file, renames the original to `.rfid.bak` and promotes the new
file. Failure to promote attempts to restore the original. Leftover temporary
or backup files are preserved and block a second edit. After power loss or
failed recovery, inspect these copies on the card before removing either one.
The file list excludes temporary files, backups and text reports.

A firmware update does not erase these microSD files. The old `rfid_store`
in-memory library remains a separately labelled compatibility interface and is
not automatically migrated to files; its text metadata may lack full raw data.
Legacy I40134 records are converted when opened rather than rewritten
silently on the card. A later Save or Edit creates the current Indala26 record.

## Console and Companion

See [terminal commands](../console/README.md#native-lf-rfid) and the
[wire contract](../host_link/rf-commands.md#asynchronous-native-lf-rfid).
The native UI, UART and authenticated Companion handlers use the same worker
for read, emulate, write, save, load, list, locate, edit, rename, delete, record details,
signal statistics, RAW listing, exact lookup and file analysis, file information, search,
folder creation, moves, RAW filename changes and deletion, favorites,
Flipper-compatible RAW capture and replay, memory plans, public EM4305 settings,
authenticated EM4305 word reads and writes, field detection,
tuning and library preparation. Catalog labels, timer previews and filename suggestions are
synchronous. In Field and carrier, Timer preview converts the target to
ticks or fills both target inputs from ticks. Estimate shows the calculated
frequency and duty to four decimal places. Only Start carrier tune
or Apply adjustment submits a drive request. A refused preview leaves the
inputs intact. Starting Tune, applying an adjustment or stopping clears
the old preview message. On older firmware, the direct Hz and duty inputs remain
available. The browser accepts the legacy catalog and disables adjustments after a failed
poll until the same active tuning job has been confirmed again.
The browser keeps the original Tune target separately from editable inputs.
The first window and all windows before an adjustment must match that target.
With labeled catalogs the browser requests Tune POLL v6. It checks the
first eligible window and the target pair before confirming a change.
On explicit initial refusal it tries v2 and then v1. These older replies
can show matching values without confirming timing.
For Field and Tune, a failed poll clears the live sample and adjustment
message. Stop and Close clear these values while release is pending.
An in-flight poll cannot restore them during release. A confirmed terminal
result is still displayed. If release fails, the dialog keeps Stop available
and reports the uncertainty. Keeping an unsaved edit after release without
a final poll preserves the editor and marks the result unknown.
With a labeled catalog, the browser requests POLL v7 for Read and v9 for Load and Edit.
The display summary appears below the protocol and stored size. Read v4,
v5 and v7 return the latest events. The browser compares event counts and
overlapping entries to its previous verified reply. It tries an explicitly
rejected initial POLL on the same ticket in the order 7, 5, 4, 3, 2, 1 for
Read, 9, 7, 5, 3, 1 for Load and 9, 1 for Edit. Timeout or a malformed result never triggers a
downgrade. Editing or clearing the input
removes the old description. The terminal shows it after a successful
scan or load. On Done, `rfid job` also shows the fields of the stored
record before its hex data. Load includes the path associated with the
accepted ticket. `rfid_protocol_describe_record` reads only the record in
memory. `rfid info` adds the calculated layout.
The browser prefixes Record details with the reviewed path only while
the selected folder, name and editor still match the last confirmed file.
A name suggestion, name edit or change of record clears the displayed Info
report. This path comes from the client, outside the Info response.
Ctrl+C on an empty console line requests cancellation of that console's
active LF radio job, RAW listing, RAW lookup, RAW analysis, search, file information,
folder creation, file move, RAW rename or deletion, or favorites job.
`rfid job` confirms release.
The interrupt checks ownership and lifecycle before requesting cancellation.
Host Link STOP checks the same state before acknowledging release. It can
confirm that ownership ended even if POLL rejects the result payload.
All POLL versions, the screen and the console reject contradictory stage,
ticket, operation, completion, record length and submission fields. A fixed
reader requires the exact protocol or a catalog member of the selected
ASK or PSK group. The browser also checks this on fallback to v1.
An admission conflict reports a busy worker. The local screen and console
identify an allocation failure separately. A transport error without a
ticket remains uncertain. Read and Load expose
data only on Done. A submitted write can have a diagnostic record during
Stopping or Failed. It cannot confirm completion or replace the editor.
The browser checks the returned operation and compares a successful readback
with its saved request. The terminal withholds diagnostic bytes and returns
an error if a submitted write ends without verification, even on cancellation.
A file selection commits the name and bytes together after a successful load.
Parent folder restores the previous page after a successful listing. Library
root starts a new listing from the beginning. Checking the editor's delete
confirmation shows up to seven bytes only when the editor still corresponds
to the same reviewed path. Editing invalidates the preview. Both interfaces
use local text here. Neither reads the card again or guards against outside
changes to the file between review and deletion. The separate File actions
review identifies the source by its folder and name without a data preview.
A fresh read clears the file association. A submitted request consumes existing
confirmations. The browser enforces strict page order and cursor advancement.
A confirmed Busy, Invalid argument or Unsupported refusal allows edits without
issuing Stop. If a change cannot be confirmed, it discards the cached list and directs the
user to check the file before retrying. Stop and Close share a single cleanup
request sequence. A terminal result received during Stop is applied once.
Disconnect retires pending requests without replaying writes.

| Consumer | RFID interface | Verification |
| --- | --- | --- |
| Highboy | Native screens and explicit write, edit and delete confirmation | Production LVGL, simulated service |
| Terminal | UART commands, job status, stop, empty-prompt Ctrl+C and cleanup retry | ESP-IDF line editing, argument parsing and production handlers with real metadata and file services, simulated failures |
| WebUI | C5 workbench, catalog, activity, cancellation and microSD pages | Browser fixtures and bundle checks |
| BLE and USB | Authenticated P4 dispatch, ticket ownership, results and disconnect cleanup. The [maintenance client](../host_link/rf-commands.md#rfid-maintenance-client) covers the library, catalog, suggestions, memory plans, timer preview, passive field detection, signal statistics, RAW capture/replay and authenticated EM4305 memory operations | Production authentication and fragmentation with simulated serial and GATT endpoints. Physical links remain unverified |
| Qt desktop, separate source distribution | Existing maintenance surface only | Excluded from this parity scope by request; no Qt changes are claimed |

The embedded browser connects over HTTP. The desktop client is built separately
and uses its own RFID connection. Firmware and WebUI updates do not install it.
The desktop **Active tests** tab separates the two-second signal analysis and
public settings query from passive diagnostics. Opening the tab leaves the
field off. These operations transfer no tag payloads or individual RAW samples.
Changing the selected file clears its predecessor's metadata or RAW report
and any related error. Selecting the same row keeps its report open.
The USB reference tester's legacy `rfid read` remains
the bounded compatibility operation. Legacy single EM4100 READ and the application SDK ABI keep
existing IDs/layouts. The new operations use additional IDs, not renamed aliases.

## Port provenance and maintenance

Protocol framing/modulation mathematics are adapted from the GPL-3.0-or-later
LF implementation at reference revision
`d3f89dfe2ef6b01839201598e9be1590cba80322` (2026-08-18),
`lib/lfrfid/protocols` and its bit/Manchester/FSK helpers. The Electra author notice
is preserved in its adapted source. Native modules replace allocation, logging,
state types, lifecycle and hardware access; rendering and storage are separate.
The local reference checkout is not needed to build. This source-level adaptation
requires local changes and is an explicitly documented dependency exception,
registered under the existing Service architecture root rather than vendored as
an unmodified foreign component.

For updates, compare the pinned reference's timing, parity, framing and programming
plans, adapt affected native codecs, preserve attribution, and update regression
vectors/capability documentation together. Do not reintroduce Furi headers or
silently replace protocol IDs. Independent waveform fixtures for EM4100, H10301,
IoProxXSF and FDX-B originate from the reference unit-test file documented in
`tools/highboy/tests/rfid_reference_vectors.h`. For the FDX-B animal example,
the [protocol test](../../tools/highboy/tests/rfid_protocol_test.c)
checks the 206 levels and durations of one computed period against the
reference starting at the first sample. The codec restores its initial
position after measuring the period. A circular shift, truncation or a
change to any single level or duration fails this check.

The two animal codecs use native state and the shared bit and modem helpers.
The registered test compares aggregate values from the pinned reference
revision over 1,280 synthetic FDX-A records and 1,024 animal FDX-B records.
It checks the first period from the codec, the first accepted sample,
the number and contents of accepted records over four periods and the
in-memory programming plans. FDX-B also checks the public buffer from
the first sample. The FDX-A zero-ID test uses 83 fixed run lengths from
the reference's second period. The test expands them to 1,080 intervals
without invoking the Highboy encoder and checks the receiver filters.
It also checks a fresh start and a restart. The FDX-A public buffer
starts on the same boundary as the reference's second period. Its last
oscillation carries into the first bit. The codec's first two startup
intervals can differ from that steady period. The repeated buffer cannot
represent a separate startup.
A further 1,312 cases check acceptance positions when durations change,
including the boundaries of both FDX-B windows. Separate checks cover
incomplete pairs, missing group markers, a data error with unchanged check
bytes and a fresh start after a partial frame. These are software tests,
with no measurement at the antenna or programming of a tag.

## Validation and delivery

The [file tests](../../tools/highboy/tests/rfid_file_test.c) cover truncated
RAW files, mixed-case names, invalid counters, chunk boundaries, cancellation
and allocation, read and close failures. They also check the 4 MiB limit,
64-bit totals and a report with no valid periods. The [service fixture](../../tools/highboy/test_rfid_service.py)
checks UART, browser and Python maintenance results against the P4 worker, including simulated
BLE and USB frames and FAT16, FAT32 and exFAT disks in RAM. A host
directory tests both files at the size limit and the failure of the second
file one byte above or below that size. A separate
[signed session](../../tools/highboy/tests/rfid_session.c) uses the CLI,
P4 authentication and frame processing, transport callbacks and worker
with a temporary host directory. It checks 632-byte authenticated
responses for both lookup operations, a 201-byte rename payload, loss of an acknowledgement
after a rename and ticket retirement when pairing again. The signed session
also pauses passive measurement at the second window. The first STOP still
reports ownership. A subsequent STOP and terminal POLL confirm release
before another measurement starts. Another case pauses a Pin after the
lookup and before the index write. Cancellation and disconnection both
leave the previous index and the source file intact. The signed tests also
exercise the public configuration query and both signal modes, including
cancellation before a report save and a name conflict with zero RF activity.
The separate desktop test suite calls
`build_interop()` from the same service fixture to exercise its own client.
The offscreen UI test follows search and favorite entries to their exact
record and RAW pages, visits preceding pages and checks return from a child folder
with and without that folder still present.
CDC, GATT, SPI, NVS, counter inputs and task scheduling are simulated.

The UART fixture sends Ctrl+C
at a storage yield during a directory scan, RAW lookup and file read, checks release
and compares the source bytes. The same test also stops all three operations
through Host Link and disconnects during a new analysis. It checks that
the P4 retires the ticket and releases storage and power. The LVGL picker, Files launch and report run
against a simulated service. No physical card is required.

Registered host runners cover the report for all 26 formats, unknown variants,
year boundaries, FDX-A parity and ID masking at all five positions, all
1,024 FDX-B country values, the 38 individual national ID bits, all 65,536
control-field combinations, all 16,384 combinations of temperature sample,
parity, reserved bits and the animal and additional block flags, exact and
short UTF-8 buffers,
invalid headers, the 20-row native
limit, and real codecs (26 round-trips including modeled PSK),
reference frames, deterministic noise, bounded encoding/cancellation and allocation
failures; independent T5577/EM4305 waveform parsing; RMT callback queues, owner
isolation and failure retention, worker lifecycle and readback, fixed mode
selection, zero-pulse reports, record diagnostics, storage failures and rollback,
and actual console/wire handlers. The file runner checks both UTF-8 paths
and the 128 extended bytes of the SDK CP437 table. It uses temporary host files,
synthetic directory entries and injected I/O errors. Radio, clock and scheduler
dependencies are explicit fakes. Timer tests compare all 77501 target frequencies and 801 duty values
separately and convert all 145550 supported divider and high-time pairs
in both directions. Every pair's displayed values are compared with a
four-decimal host reference. Browser tests check every valid value of each
coordinate, including half cases. The worker tests check the accepted frequency
limits and reject the next value on either side for every target. Both the
worker and browser tests reject duty feedback one thousandth above or below
the expected value for every legal duty setting. The integration fixture checks
estimate, request and sampled settings separately. Counter tests cover a high-limit wrap,
delayed and invalid measurement windows and shutdown after injected errors.
The registered `test_rfid_service.py` also connects the
production browser codec to the C Host Link handler, worker, report formatter
and file service. It checks 26 synthetic records and reports, four pages,
file mutations and rejection cases. The host test also verifies that editing
a malformed or unsupported file preserves its exact contents. A fixed table
checks protocol IDs, names,
byte lengths, ASK/PSK flags, confirmations, family labels and encoded lengths.
The host case passes quoted commands through the IDF argument splitter and
checks the console catalog, all report lines and page cursors against the
browser. A separate threaded case drives Field and Tune from the browser
codec through the Host Link handler, service worker and production LF driver.
Barriers around simulated PCNT windows exercise adjustments, cancellation,
cleanup retries, disconnect and reentry with simulated SDK calls. The test
observes window 1 again after admission, the already selected window 2,
then the first eligible window 3. Service tests cover equal settings,
deadline expiry, last-window refusal and updated requests during a pause.
It also exercises [BLE and USB fragmentation](../host_link/rf-commands.md#asynchronous-native-lf-rfid).
The test runs on a temporary host directory and on RAM-backed FAT16, FAT32
and exFAT volumes. It also checks mixed-case extensions, an accented folder,
nested edits, a maximum-length 201-byte rename and independent records with
the same basename in the root and a subfolder. They also check nested
folder creation, moves to and from the root, conflicting destinations
and unchanged RAW statistics across a move and rename. They check that
renaming keeps the favorite and deleting removes it. Favorites tests check
persistence across remounts, all ten CP437 case pairs, exact page lookup
after pinning a case variant, a maximum-size page and reordering across pages.
The host fixture checks cancellation before an index change, failed directory
reads and index recovery after write and file-operation failures.
The authenticated USB and BLE fixtures also check historical record
classification, omission of file contents from reports and preservation of
the original modification time. The desktop tests use the same P4 parser.
On each RAM-backed filesystem an archived file starts in an accented folder.
The test pins, moves and renames it across remounts, checks its favorite,
search result and selected row, and verifies every byte of the final file,
including comments and CRLF line endings.
The separate `/lfrfid` fixtures check an archive fixture and a second
card with both roots populated. Each archive fixture contains a
mixed-case ASK/PSK pair with different sizes. The test checks the same
two sections starting from either file and compares both files byte for
byte after remount. The host file fixture also splits a pair across roots,
interrupts each part and injects failures while opening the second part. The WebUI adapter checks 105 entries on
27 pages, repeated names across roots, filtered searches and remounts.
The volume cases compile the [pinned FatFS](../fatfs/README.md) with CP437, dynamic buffers
and the SDK's open-flag and error conversions. A test adapter models POSIX
and stdio calls for a single worker. Each operation releases its handles
before the volume is remounted. On a fresh FAT16, FAT32 or exFAT volume,
two Prepare requests create the root exactly once. The tests also check
the same operation on a full volume and a conflicting file at the directory
path. They cover case collisions, editing a 63-byte name, renaming between
two 63-byte names and saving or editing with no free clusters. The original survives a full volume and saving
works again after freeing space. In file cases the worker runs synchronously
before task creation returns.
An attempt to use radio hardware aborts the file and metadata cases.
The worker fixture also injects a repeated cursor, a page before its cursor,
an oversized child path, the reserved folder and mixed-case extensions
or folders in files-only results. Adapter tests cover invalid counts,
duplicate or unsorted entries, missing terminators, malformed UTF-8 and
control bytes. The session retirement test checks that a delayed disconnect
preserves the current list selection and that teardown clears both names. A rejected page leaves no partial output.
The UI tests verify recovery to the confirmed list or the open record.
For each browser, the file tests exercise every position in shuffled
directories of 1 to 35 entries and the last two pages at 4,096 entries.
The UI tests cover sparse cursor history, folder substitution, failure to
grow PSRAM history, cancellation and delayed callbacks. The integration fixture
checks exact selection through the WebUI codec and P4 worker on RAM-backed
FAT16, FAT32 and exFAT. Transport fixtures exercise 602-byte Locate and
RawLocate replies and the original 536-byte List reply with simulated BLE and USB.

A separate diagnostic scenario exercises the production RMT driver, service,
UART, WebUI codec and BLE/USB callbacks with simulated peripherals. Synthetic
responses cover valid settings, bad parity and no reply. ASK and PSK text
files match the aggregate reports. A synthetic transient followed by a read
timeout exercises all five Read POLL versions, including a signal that
ended between polls. The worker tests include cancellation, transient
signals, history rotation and delayed power release. The native LVGL
tests reject a completed Load without a valid record and check navigation
with event history visible, including Stop and recovery after expiry.
The runner compares the 26 Load summaries on UART and Host Link v9 and v7,
checks the original v5 and v3 descriptions and exercises two cancellation cycles through the
generated ESP-IDF console editor during passive measurement. The live adjustment fixture exercises an LEDC pause and resume across
measurement windows. Driver and service tests inject pause, resume and
cleanup faults and cancel the job before resumption. The protocol runner checks both formats,
five rates, delay settings, edge alignment, inverted levels, jitter, incomplete
and ambiguous replies and each single-bit fault in a 53-bit reply. Driver
tests exercise both callback orders, preexisting input, failed submission,
ownership and retryable shutdown. The service runner exercises final power-off
during task creation, creation failure, active tuning, listing, power release
and a manual field. A separate integration case uses the real service and
Host Link dispatch with a simulated passive counter. The WebUI client sees
cancellation with the last complete sample and a busy refusal on the next
START. After the worker has exited, the integration case independently
forces each output high and checks that shutdown succeeds only after both
read low. The [charger test](../../tools/highboy/tests/test_shutdown.py)
uses a simulated LF service for retry and storage behavior. The native UI
test exercises the USB and battery shutdown screens with LVGL, simulated
result codes and allocation faults. No runner transmits RF.

The [retirement test](../../tools/host_link/test_session_retirement.py)
runs the P4 session and ticket cleanup functions with a simulated scheduler,
unrelated peripherals and two transport callbacks. It checks disconnect while
a job is running, stopping or complete, a stale session release, a UART job
in progress and transport reentry. Separate tests cover waiting for transport
release in the Companion supervisor and refusing a USB route change while a
peripheral remains active.

The UI runner links LVGL, the keyboard, confirmation component, native catalog
and report formatter. It checks the 26 record reports, all 26 memory plans,
the public configuration success and failure screens, signal reports, timed
returns, focus, scrolling and return navigation at 240×320 and 320×240.
The two loops that check every report row and every protocol label in a
confirmation keep layout and timer processing while skipping intermediate
redraws to the mock display. All snapshots use normal LVGL drawing. It checks the 128
extended code points against the fonts in actual widgets and renders similar
accented names with the shipped `default` and `cyber_blue` themes plus a
synthetic light palette. The [UI runner](../../tools/highboy/tests/test_rfid_native_ui.py)
loads the shipped palettes through the P4 loader and cJSON. Only the light
fixture bypasses the firmware's [black background policy](../ui/README.md#black-page-backgrounds).
The status header uses the production widgets, timer, deletion callbacks,
Inter font and icon artwork with simulated status values.

Two temporary SD theme directories exercise `theme.conf` and the `theme.json`
fallback, including dark text, derived colors and a custom focus border.
The checks cover the menu, passive measurement, timer preview, error card
and return to flash themes. A separate case queues a theme change through
the P4 Host Link handler during a simulated measurement. It verifies pending
and busy responses, completion, a persistence failure, one cancellation and
no restart after late cleanup. Navigation, settings writes, SD asset overrides
and hardware are simulated. EM4100 and FDX-B examples also check computed
word counts. Browser tests exercise the actual wire/session/dialog and retired
connections, including an active Load, a delayed `close` event, immediate
reentry and separate version negotiation for Read, Load and Tune.

The private font data in `ui/screens/rfid/rfid_font_data.h` ships in the P4
application. Its two 4-bit glyph sets use 10,121 bitmap bytes plus descriptors.
[The generator](../../tools/highboy/make_rfid_font.py) uses Pillow and verifies
the Montserrat Medium and DejaVu Sans inputs supplied with the pinned LVGL.
Run `python3 tools/highboy/make_rfid_font.py` in the project test environment
to regenerate the header. It includes both upstream font notices. The normal
firmware build uses the checked-in data directly.

These runners are registered in `test.command`, `test_ui.command` and the existing
WebUI test glob, reached by `./tools/build.sh --test`. Rebuild both canonical
P4/C5 targets for delivery and regenerate/verify the Companion bundle using
`node build.mjs` / `python3 verify_bundle.py` in `companion_web`.
The implementation is in the P4 application; the served browser bundle is embedded
in the C5 application. The P4 uses the existing [RFID cover image](../../firmware_p4/assets/frames/rfid_frame_0.png)
and [contactless icon](../../firmware_p4/assets/icons/contactless.png).
The [asset converter](../../tools/png_to_bin/png_conversor_to_bin.sh) produces
the rotated frames from the first image. The P4 full update installs the assets.
An app-only update leaves them in place. No new partition, NVS schema or SD
asset deployment is needed. Flash is a separate action.

Still required on hardware: validate DA/CL levels and both output polarities,
carrier/timing/range, EM4305 inquiry and response timing, multiple actual
tags/readers, T5577/EM4305 write-and-readback,
interrupt/cache behavior, cancellation during programming, repeated cleanup,
stack/heap headroom and sleep entry. Offline success does not replace these checks.
