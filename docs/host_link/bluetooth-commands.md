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

# Bluetooth command reference (host link)

Byte-level request/response contract for **every Bluetooth (BLE) command** the
companion app can issue over the host link (USB CDC or BLE). Companion to
[`wifi-commands.md`](./wifi-commands.md); same conventions. Read
[`app-guide.md`](./app-guide.md) first (envelope, handshake, sessions/streams,
data pipe).

All multi-byte integers are **little-endian**; wire structs are
`__attribute__((packed))` unless noted. Every command is a `CMD` frame with
`category = 0x02` (`SPI_CAT_BT`) and the `op` below. Every response is a `RESP`
whose payload is `[status u8][data...]` (`0` OK, `1` BUSY, `2` ERROR,
`3` UNSUPPORTED, `4` INVALID_ARG). "resp: none" = just the status byte.

Source of truth: `spi_protocol.h` and the C5
`Service/spi_bridge/bt_dispatcher.c`.

> BLE radio note: the C5 shares one NimBLE host across this attack suite, the
> host-link BLE transport, Meshtastic and MeshCore - they are mutually exclusive.
> The dispatcher tears down the mesh/host GATT servers when a BT attack command
> needs the radio (`bt_ensure_service_ready`).

---

## 1. Result delivery patterns

Same three shapes as WiFi (see [`wifi-commands.md`](./wifi-commands.md) §1):
**immediate**, **list via data pipe** (`CMD category=0x00 op=0x05`,
`[index u16]`; `0xFFFF` -> `[count u16]`, `0..count-1` -> one record), and
**session + stream** (`RESP` data `[session_id u32]`, then pushed `STREAM`
frames; heartbeat with `SESSION_HEARTBEAT`, end with `SESSION_STOP`).

The BLE **scan** (`0x50`) is asynchronous: it returns `OK`/`BUSY` immediately;
poll **`BT_SCAN_STATUS` (`0x7F`)** - `RESP` data `[busy u8]` - until `0`, then
read the results from the data pipe. The scan shares the C5 async runner with the
WiFi scans, so only one scan runs at a time.

---

## 2. Service & radio control

The embedded WebUI Bluetooth page displays GET_INFO state from the C5: running,
initialized, address and connected-peer count. Enable/disable uses the same
START/STOP operations as firmware settings; advertisement controls use START_ADV
and STOP_ADV. No optimistic browser-only radio state is stored. The page queries
GET_INFO again after a successful action or discovery pass (discovery can start
the service itself). Radio changes are refused by the page while discovery is
pending, and the C5 still enforces its own scan/session admission guards.
Disabling BLE drops its peers but does not stop the Wi-Fi WebUI transport.


| op | name | request | response |
|----|------|---------|----------|
| `0x54` | `BT_INIT` | none | none |
| `0x55` | `BT_DEINIT` | none | none |
| `0x56` | `BT_START` | none | none |
| `0x57` | `BT_STOP` | none | none (deinitializes the stack) |
| `0x53` | `BT_GET_INFO` | none | `spi_bt_info_t` (§7) |
| `0x51` | `BT_CONNECT` | `addr[6]` + `[addr_type u8]` | none |
| `0x52` | `BT_DISCONNECT` | none | none (drops all connections) |
| `0x58` | `BT_SET_RANDOM_MAC` | none | none |
| `0x59` | `BT_START_ADV` | none | none |
| `0x5A` | `BT_STOP_ADV` | none | none |
| `0x5B` | `BT_SET_MAX_POWER` | none | none |
| `0x5E` | `BT_GET_ADDR_TYPE` | none | `[addr_type u8]` (own address type) |
| `0x5F` | `BT_SAVE_ANNOUNCE_CFG` | exact `spi_bt_announce_config_t` (§7) | none |
| `0x7A` | `BT_GET_ANNOUNCE_CFG` | none | config (33 bytes), name limit u8, peer limit u8 |

The WebUI advertising preferences read saved C5 settings without starting BLE.
The 35-byte response contains `name[32]`, `max_conn`, maximum name UTF-8 bytes
and the compiled maximum peer count. A missing file returns the same defaults as
native initialization; unreadable, malformed, empty or oversized files return an
error and are not silently overwritten. Parsing is bounded to a 512-byte PSRAM
buffer and a flat JSON object. Save validates an exact 33-byte request, a terminated
name, 1–29 name bytes and the compiled peer limit, and reports checked flash-write
completion. These saved settings apply on the next generic BLE initialization;
WebUI does not disconnect current peers automatically to apply them. Discovery
must finish before saving from this page.

`addr_type` is the NimBLE own/peer address type (`0` public, `1` random, ...).

---

## 3. Scan & device tracker

| op | name | request | response | pattern |
|----|------|---------|----------|---------|
| `0x50` | `BT_SCAN` | optional `[duration_ms u32]` (default 5000) | none (async) | poll `0x7F`, data pipe -> `bluetooth_service_scan_result_t` (§7) |
| `0x7F` | `BT_SCAN_STATUS` | none | `[busy u8]` | immediate |
| `0x5C` | `BT_TRACKER_START` | `addr[6]` | none | starts RSSI follow of one device |
| `0x5D` | `BT_TRACKER_STOP` | none | none | |
| `0x7B` | `BT_TRACKER_STATUS` | none | version=1, active u8, valid u8, RSSI i8, address[6], age_ms LE32 (14 bytes) | synchronized C5 snapshot |

`BT_TRACKER_START` (`0x5C`) follows the RSSI of a **specific** address. It is
distinct from `BT_APP_TRACKER` (`0x65`), which is the AirTag/tracker-**detector**.
The snapshot is collected even without a local RSSI callback. Age saturates at
UINT32_MAX, also used when there is no valid sample. Consumers must check active,
valid and age; a stored RSSI alone is not evidence that a target is still nearby.
Stop, host reset, teardown and discovery completion invalidate the sample.
The P4 service getter validates framing and clears outputs on failed reads.
Tracker STOP reports cancellation failures and retains active state for retry;
it does not cancel an unrelated discovery when the tracker is inactive. Late
advertisements/completion events from a previous tracking generation cannot
update/invalidate the new target. P4 Companion retains ownership after a lost
start acknowledgement and retries tracker STOP during session retirement.
Native UI and WebUI polling integration remains pending; never call the
blocking SPI getter directly from an LVGL timer.

---

## 4. Attacks, detectors, GATT

| op | name | request | response | pattern |
|----|------|---------|----------|---------|
| `0x60` | `BT_APP_SCANNER` | none | none | starts the on-device continuous scanner; results are saved to **C5 flash** (`/storage/ble/scanned_devices.json`), **not** exposed to the app - use `BT_SCAN` (`0x50`) for app-retrievable results |
| `0x61` | `BT_APP_SNIFFER` | none | `[session_id u32]` | session + stream -> `spi_ble_sniffer_frame_t` (§7) |
| `0x62` | `BT_APP_SPAM` | `[attack_index u8]` (§6) | `[session_id u32]` | session |
| `0x63` | `BT_APP_FLOOD` | `addr[6]` + `[addr_type u8]` | `[session_id u32]` | session (connect flood) |
| `0x64` | `BT_APP_SKIMMER` | none | `[session_id u32]` | session (skimmer detector) |
| `0x65` | `BT_APP_TRACKER` | none | `[session_id u32]` | session (AirTag/tracker detector) |
| `0x66` | `BT_APP_GATT_EXP` | `addr[6]` + `[addr_type u8]` | none | connects and discovers bounded services/characteristics; retrieve status/records with `0x76` / `0x77`, read with `0x78`, stop with `0x79` |

The GATT explorer refuses to replace active mesh or Companion BLE servers.
Its result cache is temporary; it does not write a GATT JSON file. See the remote
GATT contract below for the packed status and record formats.

`BT_APP_SCANNER` still saves its results on the C5. Use `BT_SCAN` (`0x50`) and
the data pipe for browser discovery; P4 file operations do not read C5 flash.

---

## 5. Spam list, HID, status

The spam **name list** is the custom set of advertised names used by the spam
attacks, persisted on the C5.

| op | name | request | response |
|----|------|---------|----------|
| `0x68` | `BT_SPAM_LIST_LOAD` | none | none; then data pipe -> each item is `char[32]` (NUL-terminated) |
| `0x69` | `BT_SPAM_LIST_BEGIN` | `[total u16]` (clamped to 64) | none |
| `0x6A` | `BT_SPAM_LIST_ITEM` | `[index u16]` + `name` (<= 31 bytes) | none |
| `0x6B` | `BT_SPAM_LIST_COMMIT` | none | none (persists the staged list) |

To save a list: `BEGIN(total)`, then one `ITEM` per entry (`index` `0..total-1`),
then `COMMIT`. To read it: `LOAD`, then pull `count` + items from the data pipe.

BLE HID keyboard (BadKB):

| op | name | request | response |
|----|------|---------|----------|
| `0x71` | `BT_HID_INIT` | none | none (starts the HID keyboard GATT service) |
| `0x72` | `BT_HID_DEINIT` | none | none |
| `0x73` | `BT_HID_IS_CONNECTED` | none | `[connected u8]` |
| `0x74` | `BT_HID_SEND_KEY` | `[modifier u8][keycode u8]` | none |

`BT_HID_SEND_KEY` sends one USB-HID usage code with a modifier bitmask (the same
codes BadUSB uses). Send a key then a zero key to release, or drive it as key
events from the app.

Status:

| op | name | request | response |
|----|------|---------|----------|
| `0x70` | `BT_L2CAP_STATUS` | none | `[running u8]` (L2CAP flood running?) |

### Defined but not wired over the host link

`BT_SCREEN_INIT` (`0x6C`), `BT_SCREEN_DEINIT` (`0x6D`), `BT_SCREEN_IS_ACTIVE`
(`0x6E`), `BT_SCREEN_SEND_PARTIAL` (`0x6F`) back a device->BLE screen-mirror
feature that has no companion-app client; they are not dispatched on the C5 and
return `ERROR`. Do not use them from the app.

---

## 6. Spam attack indices (`BT_APP_SPAM` `0x62`)

| index | attack |
|-------|--------|
| `0` | Apple Juice (Apple proximity pairing) |
| `1` | Sour Apple |
| `2` | Swift Pair (Windows) |
| `3` | Samsung |
| `4` | Android (Fast Pair) |
| `5` | Tutti Frutti (all of the above, rotating) |

---

## 7. Struct layouts

Bluetooth addresses retain NimBLE byte order on every transport: byte 0 is the
least significant octet. Display them as bytes 5 through 0, as the native UI does.
This applies to identity, scan, monitor and detector records. Keep the original
six bytes for connect and tracker requests; do not send the displayed order back
to the service. Wi-Fi MAC addresses use their existing network order and must
not receive this reversal. The WebUI reverses a copy for display only.

WebUI radio enable/disable, advertising start/stop and manual identity refresh
share the command gate. If another request owns it, the click reports busy and
does not change radio state; retry after that request completes. Background
identity polling remains silent. A completed state-changing command refreshes
the identity from C5 before reporting success.

Advertising preferences enter the saving/disabled state only after command-gate
admission. A busy Save or Reload reports the conflict without latching the form;
an accepted save prevents duplicate submission/reload until checked persistence
or failure. Failure restores both controls and retains the visible error so the
user can retry. These preferences do not change the current radio session.

```c
// BT_GET_INFO response
typedef struct {
  uint8_t mac[6];
  uint8_t running;
  uint8_t initialized;
  uint16_t connected_count;
} spi_bt_info_t;                         // packed, 10 bytes

// BT_SAVE_ANNOUNCE_CFG request
typedef struct {
  char name[32];
  uint8_t max_conn;
} spi_bt_announce_config_t;              // packed, 33 bytes

// BT_APP_SNIFFER stream record (after the [session_id u32][seq u32] meta)
typedef struct {
  uint8_t addr[6];
  uint8_t addr_type;
  int8_t rssi;
  uint8_t len;
  uint8_t data[31];                      // raw advertisement bytes, `len` valid
} spi_ble_sniffer_frame_t;               // packed, 40 bytes

// BT_SCAN / BT_APP_SCANNER data-pipe record. NOTE: this is the raw C5 struct
// (NOT packed) served directly over the pipe, so it carries native padding:
// name[0..31], uuids[32..159], addr[160..165], addr_type[166], PAD[167],
// rssi is a 4-byte little-endian int at offset 168. Total 172 bytes.
typedef struct {
  char name[32];      // NUL-terminated device name ('' if none)
  char uuids[128];    // NUL-terminated, space/comma-listed advertised UUIDs
  uint8_t addr[6];
  uint8_t addr_type;
  int rssi;           // 4-byte int, dBm
} bluetooth_service_scan_result_t;       // 172 bytes incl. padding
```

Spam-list items on the data pipe (`0x68`) are fixed `char[32]` records,
NUL-terminated.

---

## 8. Worked examples

BODY only (`[type][cat][op][payload]`); wrap in the envelope + MAC per
[`app-guide.md`](./app-guide.md).

**Scan, then read results**
```
CMD  02 50  <u32 duration, optional>   # BT_SCAN -> RESP status OK (async)
CMD  02 7F                              # BT_SCAN_STATUS -> [OK][busy]; repeat until 0
CMD  00 05  FF FF                       # count
CMD  00 05  00 00                       # first bluetooth_service_scan_result_t
```

**Info / random MAC / advertise**
```
CMD  02 53                              # BT_GET_INFO -> [OK][spi_bt_info_t]
CMD  02 58                              # BT_SET_RANDOM_MAC
CMD  02 59                              # BT_START_ADV
```

**Spam (Apple Juice) as a session**
```
CMD  02 62  00                          # BT_APP_SPAM attack 0 -> [OK][session_id u32]
CMD  FF F0  <sid u32><0 u32>            # heartbeat every ~2 s
CMD  FF F2  <sid u32>                   # SESSION_STOP
```

**Save a spam name list of 2**
```
CMD  02 69  02 00                       # BEGIN total=2
CMD  02 6A  00 00 "iPhone"              # ITEM index 0
CMD  02 6A  01 00 "Galaxy"              # ITEM index 1
CMD  02 6B                              # COMMIT
```

**BLE HID: type 'a' then release**
```
CMD  02 71                              # HID_INIT
CMD  02 73                              # HID_IS_CONNECTED -> [OK][connected]
CMD  02 74  00 04                       # SEND_KEY modifier=0 keycode=0x04 ('a')
CMD  02 74  00 00                       # SEND_KEY release
```

---

## 9. Implementation status

All commands here are handled end-to-end (P4 relay -> C5 `bt_dispatcher.c`)
except the `BT_SCREEN_*` group (§5), which has no companion client and is not
wired. `BT_GET_INFO` was corrected to return the full `spi_bt_info_t`, and the
following were wired 2026-08-24: `SET_RANDOM_MAC`, `START_ADV`, `STOP_ADV`,
`SET_MAX_POWER`, `GET_ADDR_TYPE`, `TRACKER_START/STOP`, `SAVE_ANNOUNCE_CFG`,
`APP_GATT_EXP`, `SPAM_LIST_*`, `HID_*`, and `L2CAP_STATUS`. Verify against
`spi_protocol.h` and `bt_dispatcher.c` if in doubt.
</content>

## Remote GATT

The authenticated Bluetooth relay also exposes start/status/record/read/stop
operations for the bounded [remote GATT explorer](../gatt/README.md#bounded-spi-contract).
START accepts a target address and type; success means queued, not connected.
Poll status for discovery/read completion, fetch indexed records and explicitly
stop the session. An active host-link BLE server owns NimBLE, so a remote GATT
START is refused on that transport; use the USB companion path with the C5 radio
available. The explorer does not stop an active host-link server to connect.

### Companion GATT lifecycle

The browser correlates completed values with the requested characteristic handle
as well as its local read generation. A mismatched handle stops polling and asks
for disconnect/reopen rather than labeling stale bytes as a fresh result. Errors
from pending reads or disconnect cleanup cannot update or revive a removed dialog.
The dialog tests exercise stale status, mismatched handles, late read failure and
late cleanup failure after transport loss with mocked transport/DOM.


The browser exposes services and readable characteristics from discovery results.
The P4 command worker tracks GATT starts accepted by the C5 and transport timeouts
that could conceal acceptance. Session retirement requests disconnect; ownership
remains pending until a full native status confirms IDLE or ERROR. Explicit stop
also schedules cleanup retries. A new start cannot replace an owned connection.
The C5 absolute 60-second lease is retained as a fallback if the bridge disappears.
The WebUI displays UUIDs in conventional byte order and labels partial/error ATT
reads; it does not implement pairing, writes or subscriptions.
