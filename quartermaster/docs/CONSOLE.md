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

# Quartermaster console and UART

At the stock `highboy>` prompt, run `quartermaster help`. The command is registered
with the existing P4 console, including its UART and authenticated Host Link
console routes. It uses the same service dispatcher as the native app and embedded
Companion. No extra serial driver, radio worker or authentication route is added.
Use the board's existing console connection/settings; the external GPS UART is a
separate input. Hardware UART acceptance remains pending.

| Command after `quartermaster` | Behavior |
| --- | --- |
| `status` (or no arguments) | Read live recording, GPS, counters, alerts and ownership |
| `open` | Open the stock Quartermaster screen; repeated opens preserve the current screen |
| `start` / `stop` | Start a console-owned drive / request save and stop |
| `pause` / `resume` | Explicit, repeatable recording state; resume does not toggle back to pause |
| `quiet on` / `quiet off` | Enable ten-minute Quiet / clear Quiet |
| `gps next` | Cycle configured GPS baud while idle |
| `alerts [1..8]` / `devices [1..8]` | Read a recent entry; default index 1 |
| `logs [after-id]` | Request up to four finalized logs; omit the cursor for the first page |
| `upload start wigle\|wdgwars\|wardrift <session-id>` | Upload the selected finalized log |
| `upload status` / `upload cancel` | Read progress/result / request cancellation of a console-owned upload |
| `keys status` | Read presence flags only |
| `keys set <field> <value>` | Replace one configured credential |
| `keys remove <field> confirm` | Explicitly remove one credential |
| `theme [system\|dark\|light\|bwm\|wdgwars]` | Read or save the app theme |
| `lora status\|start\|stop\|preset` | Inspect/control the receive-only LoRa worker |
| `lora packet <1..4>` | Read packet history |
| `sdr status\|start\|stop\|mode\|preset\|down\|up\|step\|gain` | Inspect/control RTL2832U/R820T2 reception; configure while idle |
| `sdr aircraft <1..16>` | Read an ADS-B aircraft, including a fresh decoded position when available |
| `node status\|stop` | Read node state / stop a console-owned node |
| `node start jcmk\|biscuit` | Start the selected C5 satellite mode |
| `node pair <1..4>` | Pair a discovered Biscuit manager by its displayed index |

Credential fields are `wigle-name`, `wigle-token`, `wdgwars` and `wardrift`.
Values must be nonempty visible ASCII and at most 256 bytes; WiGLE API Name
cannot contain a colon. Double-quote values containing spaces. Replies and
parser errors never repeat credential values. **Terminal input can be echoed or
retained in history. Prefer the masked Settings → Keys editor for real keys.**
Use synthetic keys in the simulator; it does not persist or send real credentials.

## Background operation and ownership

Native, Companion and console sessions have distinct owners: 0, 1 and 3.
Value 2 remains the idle receiver/node sentinel. Console reads do not renew a
Companion lease. Closing the native app or a Companion view cannot stop a
console-owned drive, upload, receiver or node. Console work has no connection
lease: explicitly stop/cancel it when finished. Status works for any owner;
mutations of another owner's active work return busy and leave it running.

Settings, status, log browsing, uploads and navigating within Quartermaster
preserve a running drive and its alerts. Pausing deliberately suspends capture.
Node mode reserves the C5, so stop/save the local drive and finish uploads before
starting a node. USB SDR and USB Companion cannot share the same port. Existing
radio/resource exclusions still apply; a console command does not bypass them.

Replies are bounded JSON snapshots. A successful command acknowledges admission;
it does not prove recording, saving, RF reception or remote upload acceptance.
Poll `status`, `upload status`, `lora status`, `sdr status` or `node status` until
the operation settles. Wait for drive `active=0` and upload `busy=0` before reusing
resources. Receiver ownership persists during cleanup. An uncertain response
must be followed by a status read, not an automatic repeat of an upload.

Example with an idle device:

```text
quartermaster start
quartermaster open
quartermaster status
quartermaster alerts 1
quartermaster pause
quartermaster resume
quartermaster stop
quartermaster status
quartermaster logs
quartermaster upload status
```

Once listing completes, use an actual returned session ID in `upload start`.
Uploads require saved keys and the existing Wi-Fi station connection.

## Simulator and regression checks

Run `quartermaster_highboy_sim --stock --console`, or the packaged
**Start Quartermaster Console.cmd**. The app and terminal share the production
parser, dispatcher, JSON contracts, recorder and renderer. Radio, GPS, uploads
and manager traffic remain synthetic. Terminal input is read in bounded chunks
without blocking rendering/capture; malformed and overlong lines are rejected.
The usual simulator launcher still works without a console.

`--headless --console-exercise --output <new-directory>` checks live observations
and alerts during navigation, malformed input, explicit pause/resume, foreign
owner protection, a saved-log upload, LoRa/SDR, Biscuit pairing and return to a
local drive. The exercise deliberately delays upload completion by six seconds and waits for
node progress before proceeding; it exits on completion or fails at sixty seconds.
The CTest `console` suite invokes the actual registered handler;
worker/UI suites test console ownership, cleanup and Companion lease isolation.
The console editor test covers command completion. These checks do not replace
UART, SD, GPS, RF or Ultra/Pro acceptance on the delivered hardware.
