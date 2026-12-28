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

# Themes and native nodes

Settings → Theme offers Follow system, Dark, Light, BWM and WDGWars. The four
Quartermaster palettes follow the Cardputer Zero reference. Follow system is
the default and uses the live TentacleOS theme, including themes loaded from SD.
The app stores its choice separately in NVS (`qm_prefs/theme`); it does not change
the launcher theme. Applying a palette rebuilds app styles without stopping a
drive, alerts, an upload or a receiver. A failed save keeps the previous choice.
Native Settings, the embedded WebUI and the shared BLE/USB Host Link expose the
same setting. The simulator retains theme selection for its current run;
`--theme 0..4` also selects a preview palette.

## Node menu

The native Nodes screen uses the existing JCMK and Biscuit Shop logos from
Quartermaster, with thin borders and two full-width cards. The original PNGs and
provenance are in `quartermaster/assets/nodes/`.

### JCMK Dual Band Wardriver

This implementation makes Highboy a passive Wi-Fi node for the native C5
protocol. It does not announce itself as a 6 GHz external node. C5 supports
2.4 and 5 GHz; local regulatory restrictions still apply to each scan.

1. Save and stop a local drive, and close Wi-Fi connections or other Wi-Fi tools.
2. Open Node → JCMK Wardriver and press OK to start discovery.
3. Select the intended core's MAC address and press OK to pair. Scanning starts
   only after a valid channel assignment from that selected core.
4. Left stops the node. Back returns to Nodes while the node remains active.
   Leaving Quartermaster stops its native-owned node and releases the radio
   after cleanup completes.

The core supplies GPS and saves observations. Highboy shows observed records,
transmission attempts, core persistence receipts, rejected records and dropped
records. A transport receipt is not reported as SD persistence. Each observation
has a random session identifier and a monotonic sequence, with bounded retry
and queue limits. A core timeout stops scanning and requires selection again.
Scans are passive; ESP-NOW transmits discovery, heartbeats and observation data.
This is a Wi-Fi node; BLE node assignments are not implemented.

The implementation targets the native legacy assignment format and version-2
delivery receipts still supported by JCMK revision
`db98fed549079bb5f1e899e131bdcd75c553d3d0` (v2.5.3). It does not implement encrypted
node pairing, the newer negotiated control lease or older receipt-less cores.
It does not alter a core's security settings. Unsupported peers cannot cause it
to begin scanning or claim receipt success.

The C5 has one shared Wi-Fi radio. Dedicated node mode is exclusive with the local
drive, Wi-Fi uploads and the embedded Wi-Fi Companion server. Native controls and
normal USB/BLE Companion commands remain available. Starting a node never silently
stops or replaces a running drive. P4 holds power and radio reservations until C5
confirms shutdown. C5 stops after five seconds without P4 polling; the Companion
owner has a separate 30-second lease. Radio initialization and cleanup failures
retain ownership until recovery completes. ESP-NOW chat and node mode share an
exclusive driver claim and cannot replace one another's callbacks.

### Biscuit Ultra / Pro

Highboy now has a native Wi-Fi node implementation for the plain-text Biscuit
manager protocol used by Dragon-Detector. Both Ultra and Pro are intended
manager targets; their physical interoperability has not been verified on
Highboy. No Highboy has been available for this work.

1. Save and stop the local drive and close Wi-Fi tools.
2. Open Node → Biscuit node and press OK. In your manager's node discovery
   interface, save the Highboy node if it is not already registered.
3. Select your manager's MAC address on Highboy and press OK. The identity sent
   to the manager is Quartermaster:1.0.0. The screen waits for a wardrive.
4. Start a Wi-Fi wardrive on the manager. A Wi-Fi role and a valid channel plan
   must both arrive and their confirmations must transmit before Highboy scans.
5. Back leaves the node running inside Quartermaster; Left stops it. Leaving
   the app stops its native-owned node. Verify records in the manager's log.

This path follows Dragon-Detector's full-size legacy text frames and the
Cardputer integration's discovery and optional role-token acknowledgement.
It does not identify as a Pager or advertise 6 GHz capability. The C5 scans the
manager's supported 2.4/5 GHz channels, including 104/108 when assigned; SDK
regulatory restrictions still apply. Scans are passive. Observations are sent
over ESP-NOW on channel 6, and the manager supplies time, location and storage.
The GPIO GPS remains available for ordinary Highboy wardriving; it does not
replace the manager's location in this node protocol.

Encrypted manager sessions and non-Wi-Fi roles return an explicit unsupported
state. The application never requests a manager security-mode change. BLE node
roles, remote firmware replacement and Pager batch records are not implemented.

The screen and Companion show observations, radio-confirmed sends and drops.
Biscuit's legacy receipt does not confirm SD persistence, so its view says
**Storage: check Biscuit log** and the shared persisted counter stays zero.
A 64-entry bounded cache suppresses repeat reports for 60 seconds unless RSSI
improves by at least 8 dB; a new role/plan resets it. The queue holds eight
records, with three radio attempts per Biscuit record. Overflow and exhausted
retries increment drops. The node holds channel 6 for at least 650 ms between
single-channel passive scans; the manager's dwell is bounded to 40–300 ms.

A stop notification or role zero stops scanning and discards queued records.
Release or 30 seconds without a manager message returns to discovery and
requires selection again. The node requests registration every 15 seconds;
a Wi-Fi role expires after 45 seconds without renewal even if heartbeats
continue. Unsupported or malformed channel plans never trigger a fallback scan.

#### Shared contract

Existing paired SPI v2 IDs remain 0x6B control and 0x6C status. Control is
[action, value]: start [0, kind] (0 JCMK, 1 Biscuit), stop [1, 0], or
pair [2, candidate_index] (0–3). The version-1 134-byte status layout is
unchanged. Both chips use the same bounded codec and checked worker lifecycle.

Host Link page 42 returns that status as JSON; action 12 wraps those same two
control bytes. Thus Biscuit start is [12, 0, 1], stop [12, 1, 0] and pairing
[12, 2, index]. Native and embedded Companion controls share the service.
USB/BLE can carry node controls; a Wi-Fi Companion connection itself occupies
the radio and receives busy rather than having its connection interrupted.

#### Simulator

Open Node → Biscuit node, start and pair with 02:00:00:00:00:01. F8 toggles
the synthetic manager's wardrive, F9 releases the node, and F10 toggles its
advertised encrypted/unsupported mode. No computer radio is accessed.
--biscuit-demo opens a running synthetic node; --biscuit-exercise runs the
production codec through discovery, pairing, waiting, assigned-channel reports,
menu navigation, stop/resume and release, then verifies a local drive and alerts.
The existing boot animation, branding, themes and other exercises remain intact.

## Upload destinations

Existing completed-drive uploads remain available for all three services:

| Service | HTTPS upload endpoint | Credential |
| --- | --- | --- |
| WiGLE | `api.wigle.net/api/v2/file/upload` | API Name and API Token |
| WDGWars | `wdgwars.pl/api/upload-csv` | API key |
| Wardrift | `wardrift.net/v1/ingest/signals` | API key |

Set credentials in Settings → Keys, select a saved drive in Logs, select the
destination and confirm upload. Existing progress, cancellation, receipt tracking,
duplicate handling and errors are retained. Upload controls operate in the
background during ordinary wardriving. No real credentials or synthetic logs were
sent to live services. Provider account receipt and later ingestion still need
physical/live-service acceptance. WDGWars' current public API guide confirms the
existing endpoint; Wardrift remains based on the current Cardputer uploader.

## Evidence and remaining checks

Host tests cover palette persistence/failure, live navigation and label bounds;
node discovery, pairing, malformed/stale/foreign packets, channel assignments,
delivery framing, receipt semantics, queue limits and timer wrap; and both actual
P4/C5 worker failure paths, exclusive ownership, disconnect lease and cleanup
retry for both families. Biscuit tests include the role token, channel plans,
5 GHz records, malformed frames, stop/release, unsupported modes and role expiry.
Simulator node activity is synthetic and labeled. Firmware builds and host
tests do not establish RF interoperability, scan coverage or runtime headroom.

On arrival, record both Ultra and Pro firmware versions, save/register the node,
verify 2.4/5 GHz records in each manager log, and test stop/restart, role renewal,
release, channel changes, sustained scans and lost-link recovery. Also test the
selected JCMK core revision with real APs, GPS and SD storage;
confirm records and receipts independently; repeat core/C5 power loss, restart,
scan errors, revoked ownership and repeated app entry/exit. Reboot to verify theme
persistence and inspect both light and dark palettes on the physical display.
Separate external Companion application source was unavailable; its client UI
still needs to consume documented Host Link pages 41/42 and controls 11/12.

## Primary references

- [Dragon-Detector native node reference](https://github.com/valleytechsolutions/Dragon-Detector/blob/cc08da2eb324ed53247e4f3ad31984c8a93fc0f7/firmware/include/node_link.h)
- [Dragon-Detector node documentation](https://github.com/valleytechsolutions/Dragon-Detector/blob/cc08da2eb324ed53247e4f3ad31984c8a93fc0f7/docs/NODE-MODES.md)
- [Quartermaster Cardputer source](https://github.com/valleytechsolutions/Quartermaster/tree/e294de051a24bdd1b1630ee45eab9400db7c3398)
- [JCMK native transport](https://github.com/justcallmekoko/ESP32DualBandWardriver/blob/db98fed549079bb5f1e899e131bdcd75c553d3d0/src/WiFiOps.cpp)
- [JCMK delivery framing](https://github.com/justcallmekoko/ESP32DualBandWardriver/blob/db98fed549079bb5f1e899e131bdcd75c553d3d0/src/DeliveryProtocol.h)
- [Biscuit dedicated C5 nodes](https://codehedge.github.io/Biscuit-Wiki/devices/node.html)
- [Biscuit public integration guide](https://codehedge.github.io/Biscuit-Wiki/3rd-party-integration/)
- [Published Pager integration](https://github.com/hak5/wifipineapplepager-payloads/pull/396)
- [WDGWars upload API](https://www.wdgwars.pl/press)
