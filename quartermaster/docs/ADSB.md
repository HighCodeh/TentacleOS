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

# Aircraft position and SDR control contract

The stock Quartermaster receiver decodes CRC-valid DF17 ADS-B airborne position
messages at 1090 MHz / 2 MS/s. It retains at most 16 aircraft and replaces the
least recently heard entry, clearing that entry's cached CPR pair.

Global airborne CPR combines a recent even/odd pair from the same ICAO and
altitude family (TC9–18 barometric or TC20–22 GNSS). Pair separation is at most
10000 ms. Invalid latitude or mismatched longitude-zone counts leave the last
fresh fix unchanged. A surface message clears airborne state. Each successful
pair uses the latest arrival and expires after 15000 ms; a callsign or altitude
message alone cannot refresh its age. Monotonic software receive time includes
USB delivery gaps and uses wrap-safe unsigned age comparisons. USB buffering
still adds timing uncertainty. Receiver GPS is not used to resolve ambiguity.

`radios.jsonl` stores aircraft coordinates under `aircraft_position`, separately
from `receiver` (the Highboy GPS fix at observation time). A missing/expired fix
is null, never zero coordinates or a later backfilled receiver fix. Native and
Companion views display coordinates, age and waiting state. Barometric altitude
supports Q-bit encoding; GNSS height and non-Q altitude remain unavailable.
Surface/local CPR, velocity, tracks/maps, UAT, MLAT, non-DF17 formats and audio
demodulation are not implemented. CRC checking does not authenticate a sender.

The original implementation follows the global airborne CPR equations in
[Junzi Sun's The 1090 Megahertz Riddle](https://mode-s.org/1090mhz/content/ads-b/3-airborne-position.html).
The published `40621D` pair is an independent known-answer fixture in
`quartermaster/tests/test_radios.cpp`, alongside additional generated edge cases.
No decoder source was copied or dependency added.

SDR Controls exposes receiver mode, spectrum frequency, four step sizes and
requested automatic/manual R820T2 gain. Settings apply only with the SDR owner
idle and survive stop/start within a session. Mode changes preserve the last
spectrum frequency. Frequency saturates at 24–1700 MHz; ADS-B is fixed at
1090 MHz. Hardware capability or gain request errors retain the startup stage.
The driver queues gain requests, so accepted settings are not register readback.
Bias-T remains off. Radio ownership, USB power guards and teardown are shared
with the stock receiver service. C5 survey, GPS, alerts and the single SD writer
remain independent of SDR navigation/configuration.

The simulator uses the same decoder, tuning model and renderer with synthetic
IQ. `--stock --radio-exercise` checks tuning, decoded coordinates, LoRa reception,
USB failure/retry, and wardrive/alert progress. `--view sdr-settings` opens the
controls directly. Firmware compilation, fixtures and simulation do not prove
RF sensitivity, dongle compatibility, sustained 2 MS/s or runtime memory margins;
those require the delivered Highboy and a suitable 1090 MHz antenna.
