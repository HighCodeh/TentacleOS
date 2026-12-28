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

# Alert reference and scope

Reference: [Quartermaster 1.5.9 e294de0](https://github.com/valleytechsolutions/Quartermaster/tree/e294de051a24bdd1b1630ee45eab9400db7c3398), specifically `alerts/recon.py`, `alerts/drive_watch.py`, `alerts/tones.py` and `radio/vendor_prefixes.py`. The starting C++ port is Quartermaster-ESP `5b8e1c5`; original license/research credits remain in `ported/`.

## Implemented behavior

All 318 current vendor rows/confidences, AP names, legacy BLE manufacturer/service/name evidence and current KARR/glasses/camera/tracker/adult-device changes are included. Adult-device alerts remain off by default. No connections or commands are sent to observed devices.

Defaults enable Flock, Axon, Meta, watchlist and KARR with medium evidence and -100 dBm floor. Watchlist matches bypass ordinary ignore/floor rules. Up to eight `ignore=` and eight `watch=` name/address wildcard rules are supported. `repeat_after_s` defaults to 900, accepts 0-86400, and zero disables re-alerting.

First-hit categories are Flock, Axon, Meta, drone, ALPR, camera, Ring, hacker hardware, LoRaWAN and watchlist. Other categories need two qualifying sightings over 400 ms in a 30-second run. Below-floor, ignored or absent signatures reset that evidence run. Presence is tracked on every observation, so continuous unclassified reception does not look like device absence. Older per-device timestamps are rejected; timer rollover is supported. Mobile categories re-arm after the configured absence; fixed camera/Raven/LoRaWAN categories stay deduplicated for the drive. Secondary categories mute for five minutes after more than 15 new identities in a sliding minute. Flock/Axon/Meta/watchlist remain active; Settings shows the suppression count. Quiet lasts ten minutes, cancels on a second press, and keeps logging.

The stock app uses a short chime through TentacleOS's audio service and respects Quiet and speaker ownership. Busy audio does not discard the saved alert. Category-specific PCM is retained in the legacy standalone profile/simulator, generated from `tones.render(tone, "low", cardputer=True)` at 22,050 Hz. Custom sound selection, Bluetooth audio and the Linux player's complete priority/banner arbitration are not included in the stock app.

The legacy radio simulator supports optional LoRaWAN header alerts. That receiver is not connected to the stock Quartermaster app yet; no LoRaWAN detections are synthesized in its place. Such header matches do not authenticate an operator or device.

## Evidence and limits

`make_alert_vectors.py` generates 1,945 category/confidence expectations from the pinned Python reference. Cases cover all vendor prefixes as AP/public BLE/randomized BLE, changed names/services/manufacturer fields, negative cases and malformed advertisements. `qm_alert_reference_tests` checks the C++ results; `qm_radio_tests` checks gating, re-arm, silence, Quiet rollover and secondary burst suppression. Passing these cases is not exhaustive equivalence.

The C5 currently provides passive AP sweeps and legacy BLE advertisements of at most 64 bytes. Extended-advertisement assembly, scan-response joining and raw management-frame acquisition are absent. Remote ID signatures can be recognized when a complete message fits, but their detailed aircraft/operator fields are not extracted.

The port holds 2,048 identities without silent eviction and eight recent alerts. Saturation is visible. Linux cross-radio folding, randomized-address handoff, banner arbitration, tracker/pairing-burst incidents, open/protected SSID conflicts and raw-frame deauthentication detection remain unimplemented. Primary-category flood summary banners are not ported; primary detections continue subject to the bounded cache. No unavailable input is replaced with simulated detection in firmware.

## Updating

Pin the owning Quartermaster commit, compare rules, update C++/vendor data, regenerate reference vectors and default tone PCM, and run native checks, simulator export checks and both IDF builds. Keep hardware acceptance separate. Update this scope when acquisition or policy support changes.
