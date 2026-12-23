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

# Peripheral integration matrix

Initial checkpoint: firmware `555742ec`, ABI 1.10; follow-up records below supersede changed rows. “Implemented” means a native
software path exists; no row has completed physical acceptance on the paired
High Boy. HID layouts, haptics and HLE remain excluded by request.

| Peripheral / operation | Device UI | Signed `.hb` ABI | Companion | Remaining acceptance / code |
| --- | --- | --- | --- | --- |
| Wi-Fi discovery / connect / sessions | Native P4→C5 services | `wifi` table | Authenticated Wi-Fi command set | Paired scan/connect/session matrix and measured live throughput (#143) |
| BLE discovery / connect / HID mouse | Native P4→C5 services | `ble` table; mouse is not an ABI entry | Authenticated Bluetooth command set | Device interoperability; remote GATT discovery/read now has a bounded native explorer; physical acceptance remains (#156) |
| NFC A/B/F/V identification | Native reader screens | `nfc.poll`, JS/Lua `nfc.poll` | READ / STATUS / RECOVER | Real cards, antenna shutdown and transport tests (#148, #156) |
| NFC Classic block access / emulation | Native services and UI | ABI 1.17 bounded Classic 1K Key A blocks; ABI 1.22 owned UID emulation; JS/Lua | Authenticated block read/write 04/05 | Task-owned emulation and retained failed-OFF cleanup implemented; four-byte Classic 1K scope; physical acceptance unverified |
| LF RFID EM4100/EM4102 compatibility read | Bounded legacy reader | `rfid.read`, JS/Lua `rfid.read` | READ / STATUS / RECOVER | Physical acceptance pending. The existing app ABI remains read-only. |
| [Native LF RFID](../rfid/README.md) | P4 worker, 26 protocols, read activity totals and recent events, short descriptions, FDX animal summaries and record details, name styles, microSD folder creation, file moves, renaming and deletion of records and RAW files in the library, favorites, metadata, Load and Edit diagnostics with source lines on Highboy and WebUI, search, exact record and RAW lookup, read-only RAW statistics for single files and ASK/PSK pairs, [archive search and inspection](../rfid/README.md#archive-on-microsd) in RFID and WebUI, direct inspection from Files, signal statistics, field detection, timer preview, tuning with retained ownership, memory plans, public EM4305 configuration and supported tag operations | No new ABI entries | [START / POLL / STOP / CATALOG / ADJUST / SUGGEST / TIMER](../host_link/rf-commands.md#asynchronous-native-lf-rfid) on authenticated Web, BLE and USB. [Qt and command-line maintenance clients](../host_link/rf-commands.md#rfid-maintenance-client) over USB and BLE | Offline integration tested with synthetic files, RMT replies, simulated PCNT/LEDC and [power-off cancellation](../rfid/README.md#architecture-and-ownership). T5577 configuration and password operations are unsupported. The separate desktop client covers maintenance, memory plans, field detection, timer preview, signal statistics and public EM4305 settings. Physical acceptance, including Qt with the paired device, is pending. |
| Infrared capture / send / library | Native RMT and bundled/SD library | ABI 1.16 decoded/raw/file/AC; JS/Lua bindings | Native capture / transmit commands | Shared app-worker lease, retained symbol cleanup and bounded single-signal file replay implemented; physical acceptance remains (#156) |
| Sub-GHz receive / raw replay / spectrum | Native CC1101 | ABI 1.21 owned RX/spectrum sessions; raw/file/bounded adapters; JS/Lua | Native handlers and streams | Windowed async lifecycle implemented; physical RX/TX/spectrum and runtime acceptance (#156) |
| LoRa MeshCore / Meshtastic | Native mesh sessions | ABI 1.23 owned raw/mesh lifecycle; copied nodes/chat/text; JS/Lua | Native chat/configuration bridge | Raw PHY and complete owned mesh teardown implemented; live RF/mesh acceptance unverified |
| LoRa airtime pacing | Shared SX1262 transmit guard | Future adapters inherit the driver guard | Existing TX callers inherit the driver guard | Host timing/concurrency tests pass; physical airtime/regional acceptance pending (#156) |
| LoRa MQTT subscription | Native Meshtastic MQTT screen | Not published | No companion MQTT API; C5 owns the network client | Bounded SPI transport, confirmed subscription and chat reception implemented; real broker and paired-device acceptance pending (#156) |
| RNode / KISS | Legacy screen is receive-only radio lab | Not published | No usable P4 KISS endpoint | Decision under #145: unsupported on this P4 profile because GPIO43/44 are SDMMC; a future endpoint needs a separate transport design |
| Power / recovery | Native diagnostics / safe mode | No power-control ABI | Existing system diagnostics | Sleep/wake/current (#135); physical watchdog/crash/recovery unverified (software completion: #153) |

## Evidence and limits

The RF ABI tests compile production wrappers and broker code with explicit
hardware/RTOS fixtures. They check capability denial, cancellation before and
after locking, typed records, A/B/F/V mapping, queue failure, concurrent kill
quiescence and wire/local routing separation. Real JS/Lua tests check both
bindings, permission rejection and refusal of an older ABI table. Existing
NFC/RFID driver, protocol-routing, CLI, IR library, Sub-GHz, Muse, USB and DOOM
tests remain in the offline suite.

The `rfread` SDK example compiles against the self-contained ABI and requests
only receive permission. It is an installation artifact for a later approved
running device, not evidence that a card was read. See [build/test evidence](TESTS.md)
and [field recording](FIELD.md).

The source/ABI matrix is complete at the user's requested code boundary for
#156. Physical acceptance remains unverified and is recorded separately in FIELD.md
and the device-specific issues; the user requested completion without waiting
for those tests. Interface coverage is recorded per peripheral and published
operation; it does not imply that every native protocol laboratory feature has
an ABI or companion command. The explicit P4 RNode decision (#145), HID layouts,
haptics and HLE exclusions remain unchanged. No device test is inferred from an
implemented row.

## MQTT follow-up

Meshtastic home now exposes the real [MQTT bridge](../mqtt/README.md): P4
codec/chat integration over a bounded SPI service, with C5-owned TCP/TLS and
confirmed subscriptions. It is a native UI feature; no new `.hb` or companion
MQTT API is published. Real broker and paired-device acceptance remain pending.

## Remote GATT follow-up

The [native GATT explorer](../gatt/README.md) replaces the reference-only catalog.
It scans, connects, discovers services/characteristics and reads permitted
attributes over C5, with cancellation, an expiring connection lease and bounded
snapshots. The authenticated USB companion can use the same Bluetooth commands;
BLE companion ownership prevents simultaneous central exploration on that chip.
No new `.hb` GATT table is published, and physical acceptance remains pending.

## Companion authentication follow-up

The [ephemeral pairing implementation](../host_link/pairing.md) now requires
X25519 transcript proofs and physical code confirmation for USB/BLE. The actual
clients verify reply MACs/counters. Real-crypto host tests and paired builds pass;
transport/button/entropy acceptance remains physical work under #156.


## ABI publication scope

#149 publishes self-contained radio types/versioned optional tables and supplies
build-local app-signing trust selection with production configuration gates.
ABI 1.22/1.23 complete the NFC/LoRa lifecycle adapters previously tracked under
#156. The unsupported P4 RNode entry remains NULL under the explicit #145 decision. The real production app identity was
explicitly deferred by the user; selecting it and establishing custody remain
requirements of the #157 release handoff. Neither that identity nor Secure Boot/
Flash Encryption (#152) is implied by a successful ABI test.
