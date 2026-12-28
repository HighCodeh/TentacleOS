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

# Source provenance and notices

| Component | Source / baseline | License and treatment |
| --- | --- | --- |
| Highboy hardware drivers and NMEA parser | High Code TentacleOS `8e530dc99e48c88372d477961d87b8b71d7eb998` | GPL-3.0-or-later; source and notices preserved |
| Passive alert classifier | Quartermaster-ESP `5b8e1c594c6fb70e0b9aedc6ba84db013ef76877` | GPL-3.0; original notices retained; adapted to the current Quartermaster reference |
| Signature research | SquachWatch-CYD by skizzophrenic, based on SquachWatch by Talking Sasquach | Original research credits retained in the import |
| Quartermaster behavioral reference | Valleytech Custom Solutions; Quartermaster 1.5.9 `e294de051a24bdd1b1630ee45eab9400db7c3398` | AP/BLE rules, vendor rows and default PCM; exact scope in ALERTS.md |
| Native RTL-SDR | hardcoreerik/esp-rtl-sdr `bf99e997f396623c017ae7db213db5903950a208` | AGPL-3.0-only; unmodified managed dependency, source/license bundled |
| USB Host | Espressif 1.6.0 | Apache-2.0 |
| LVGL | v9.4.0, `c016f72d4c125098287be5e83c0f1abed4706ee5` | MIT |
| SDL2 | 2.32.10 official MinGW development distribution | zlib |
| ESP-IDF | v6.1 | Espressif and bundled component notices apply |
| MinGW/GCC runtime | Bundled toolchain GCC 5.1.0 | Runtime notices and GCC Runtime Library Exception included with prepared simulator |
| Boot and spyglass artwork | Supplied by the Quartermaster project owner | Originals preserved; firmware source notices do not reassign artwork ownership |

The `ported/UPSTREAM_CREDITS.md` file is retained verbatim for provenance. It describes the broader Quartermaster-ESP project, so mentions of Arduino, M5Stack, Flipper, RadioLib and its original tone bank do not imply those components are built into this Highboy profile. The legacy simulator retains the generated Cardputer PCM; the stock app uses the existing audio service for a short notification chime. The combined native P4 distribution links AGPL-3.0-only esp_rtl_sdr and carries its applicable AGPL terms as well as the preserved GPL notices. The simulator and C5 do not link that component. The stock source bundle contains the complete tracked TentacleOS tree at its recorded commit. Managed dependencies remain pinned by the component manifests and included build lockfiles. The stock RTL-SDR adaptation and its license remain under the existing upstream service; Quartermaster does not add a second receiver dependency.

Node protocol behavior references JUSTCALLMEKOKO's ESP32DualBandWardriver at
`db98fed549079bb5f1e899e131bdcd75c553d3d0`; this port's C codec is independently
implemented against that wire contract. Original JCMK and Biscuit Shop logos are
reused from Quartermaster, with ownership and source notices in
`quartermaster/assets/nodes/NOTICE.md`. Brand ownership is retained; menu placement
does not imply an official partnership or endorsement.

The Biscuit adapter references Valleytech Custom Solutions' Dragon-Detector
native node link at cc08da2eb324ed53247e4f3ad31984c8a93fc0f7 and the Cardputer
Quartermaster integration above. Its protocol facts are adapted to the C5
worker with passive scans and explicit manager selection. Dragon-Detector's
MIT notice is retained in [DRAGON-DETECTOR-LICENSE.txt](DRAGON-DETECTOR-LICENSE.txt).
No Piglet source is included. These references do not establish Ultra/Pro
hardware acceptance on Highboy.
