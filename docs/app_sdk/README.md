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

# Writing an app for TentacleOS

This is the practical guide to building a **functional app** that runs on the
device without reflashing the firmware: write it on a PC, compile it, sign it,
drop it on the SD card, and launch it.

An app is a small native RISC-V program. It links against **nothing** in the
firmware: at entry it receives one pointer, `const tos_api_t *api`, and reaches
every device function through it. It runs from PSRAM in its own supervised task,
with only the capabilities the user approved.

Tooling lives in [`tools/app_sdk/`](../../tools/app_sdk). The current published ABI
is **1.30**, defined in `Service/app_runtime/include/tos_api.h`; the companion wire
operations are in
[`host_link/app-commands.md`](../host_link/app-commands.md).

---

## 1. Prerequisites

- **The ESP-IDF RISC-V toolchain** on PATH (same one the firmware uses):
  `. $IDF_PATH/export.sh` puts `riscv32-esp-elf-gcc` on PATH.
- **PyNaCl** for signing (in your *system* python, not the IDF venv):
  `pip install pynacl`.
- **A signing key trusted by the device.** The firmware only runs apps signed by
  a key in its trust store (`firmware_p4/components/Service/app_runtime/include/tos_trust_keys.h`).
  The dev key is `tools/app_sdk/keys/dev_ed25519.key`; the matching public key is
  already embedded in development builds. To select your own public key, use
  the build configuration in §6. Changing the trusted identity requires a new
  firmware candidate and the reviewed deployment process.

---

## 2. Quick start

```sh
cd tools/app_sdk
. $IDF_PATH/export.sh          # toolchain on PATH
./build.sh                     # compiles + signs every app_sdk/<name>/app.c -> <name>/app.hb
```

Copy `tools/app_sdk/hello/app.hb` to `/sdcard/apps/hello.hb` (card reader, or the
companion `FILE_WRITE`). Then on the device console:

```
apprun hello grant             # first run: approve its capabilities, then run
```

Or, on the device UI: **menu -> DEV -> Apps**, pick the app, press OK, and approve
the capability prompt. Apps live only on the SD card (`/sdcard/apps/*.hb`); the
firmware ships no built-in apps.

---

### External UHF inventory (ABI 1.29)

`api->uhf` owns an A7 USB HID reader session. `start/get/pause/clear/stop` require
`USB_HOST | RADIO_RX`; `save` additionally requires `FS_WRITE`. Capabilities do not
expose arbitrary USB output, tag writing, locking or killing. The native worker
checks the device descriptors and a CRC-valid reader identity before inventory.

`get` copies at most 64 unique IDs, read counts and session-relative first/last
observation times. A full table reports discarded new IDs without overwriting
existing entries. `pause` stops inventory; `clear` resets the visible inventory
and counts without modifying tags. `stop` is asynchronous: poll `running` until
native USB cleanup finishes. App exit requests the same native cleanup and never
leaves callbacks referencing unloaded app memory.

`save(snapshot, path, capacity)` requires at least 160 path bytes and writes the
provided table to `/sdcard/uhf/inventory-*.csv`, checking flush, sync and close;
failed output is removed. IDs are quoted and spreadsheet formula prefixes are
escaped for export. The source tag strings remain unchanged in memory.
See [UHF service](../uhf/README.md) and [UHFView](../../tools/app_sdk/uhfview/README.md).

### USB thermal camera (ABI 1.28)

`api->thermal` exposes a task-owned LSM164X CH340 USB camera session. Start requires
`usb-host`; get copies a 32x24 temperature frame and status; stop requests asynchronous
cleanup. Poll `running` until false before closing the screen. App teardown also drains
the session. `save` additionally requires `fs-write` and writes the supplied displayed
frame as a checked CSV under `/sdcard/thermal`, including its sequence and temperature
interpretation. It never substitutes a newer camera frame. `ui->get_theme` returns
a copied RGB888 palette for canvas apps. See [ThermalView](../../tools/app_sdk/thermalview/README.md).

## 3. Writing the app

A minimal app is one `app.c` with an `app_main`:

```c
#include "tos_api.h"

int app_main(const tos_api_t *api, int argc, char **argv) {
  (void)argc;
  (void)argv;
  api->log(TOS_LOG_INFO, "MYAPP", "hello from my app");
  api->led_set(0, 255, 0);     // needs the UI capability
  return 0;                      // fire-and-forget: runs once and exits
}
```

**Rules**
- Include only `tos_api.h` (from `Service/app_runtime/include`). Do **not** include
  firmware or IDF headers, and do not call libc (`printf`, `malloc`, …). Use the
  `api->` calls. The app compiles to a relocatable object with no external
  symbols; a stray libc/firmware call becomes an unresolved symbol the loader
  cannot satisfy at load time.
- `app_main` is the entry (resolved by symbol name). Its return value is logged.
- Reach everything through `api`. Capabilities you use must be granted (§4, §7).

### Long-running apps (daemons)

An app that keeps running must poll `api->should_stop()` and exit when asked, so
`appstop` can stop it cleanly:

```c
#include "tos_api.h"

int app_main(const tos_api_t *api, int argc, char **argv) {
  (void)argc; (void)argv;
  int on = 0;
  while (!api->should_stop()) {
    on = !on;
    api->led_set(0, on ? 40 : 0, 0);
    api->delay_ms(300);          // yields and feeds the watchdog
  }
  api->led_set(0, 0, 0);
  return 0;
}
```

An app that loops **without** yielding (`delay_ms`/`yield`) or ignores
`should_stop` will be force-killed after a timeout — do not rely on that.

An app driving a radio should also poll `api->resource_lost()`: it goes nonzero
when the on-device UI or the companion preempts a radio the app held (the app's
C5 session is already stopped), so the app can stop or back off instead of
talking to a session that is gone:

```c
while (!api->should_stop() && !api->resource_lost()) {
  // ... use the session started earlier ...
  api->delay_ms(200);
}
```

---

## 4. The host API (`tos_api_t`)

The full contract is `Service/app_runtime/include/tos_api.h`. ABI version 1.30.

| Call | Capability | Notes |
|------|-----------|-------|
| `log(level, tag, fmt, …)` | — | `level` is `tos_log_level_t` |
| `mem_alloc(n)` / `mem_free(p)` | — | charged to the app's 1 MB arena; leaks reclaimed on exit |
| `delay_ms(ms)` | — | blocks, feeds the watchdog |
| `yield()` | — | cooperative yield (also feeds the watchdog) |
| `should_stop()` | — | nonzero once `appstop` was called |
| `resource_lost()` | — | nonzero once a radio the app held was preempted by the UI/companion |
| `host_link_register(h)` / `host_link_unregister(cat, op)` | `hostlink` | add a companion command; ABI 1.30 drains in-flight callbacks before successful unregister returns; auto-removed on exit |
| `console_register(cmd, help, func)` / `console_unregister(cmd)` | `console` | add a shell command; auto-removed on exit |
| `led_set(r, g, b)` | `ui` | RGB status LED |

The surface grows additively (minor ABI bumps); an app built against 1.x keeps
running on any firmware with the same major and a >= minor.

### Host Link callback lifetime (ABI 1.30)

ABI 1.30 changes the lifetime guarantee without changing the API table layout.
Successful `host_link_unregister` first stops new dispatches and waits for every
already claimed callback to return. Only then may the app free handler data or
finish unloading. Runtime teardown uses the same draining path. Apps that depend
on this guarantee must require minor 30 in their signed bundle; older apps remain
compatible with the newer runtime.

Callbacks execute on the Host Link worker, outside the app task and its task-local
capability context. Keep them short: validate and copy bounded data, then let the
app task render or perform app API operations. A callback must never wait for the
app task that is unregistering it. Self/ancestor removal through the native
dispatcher returns `ESP_ERR_INVALID_STATE` without removing the handler; unregister
through the app API belongs in the app task. Do not free callback state after a
failed unregister.

Registration rejects overlapping ranges, a full registry or cleanup ledger, and
response capacities above the shared 3072-byte scratch buffer. Each invocation
also bounds the response by the actual buffer supplied. The app wrapper permits
unregister only for that app's recorded handlers and forgets a record only after
successful unregister, so later teardown cannot remove another app's replacement
handler. See the [Host Link lifetime contract](../host_link/README.md) and
`tools/host_link/test_dispatch_lifetime.py` for the concurrent teardown checks.

### Subsystems (`api->wifi`, …)

Bigger areas are their own sub-struct reached by a pointer, so calls read as
`api->wifi->scan()`. WiFi came first (ABI 1.2) and BLE followed (ABI 1.3); the
same shape is how every future subsystem (ir, subghz, …) is added.

**`api->wifi`** — full reference in `tos_api.h` (`tos_wifi_api_t`):

| Call | Capability | Notes |
|------|-----------|-------|
| `scan()` | `radio-rx` | blocks until the scan finishes |
| `ap_count()` / `ap_get(i, &ap)` | `radio-rx` | read results after `scan()`; `ap` is `tos_wifi_ap_t` |
| `is_connected()` / `connected_ssid()` | — | station state |
| `connect(ssid, pass)` / `disconnect()` | `radio-tx` | join / leave an AP |
| `sniffer_start(type, ch, monitor, &sid)` | `radio-rx` | 802.11 sniffer; returns a session id |
| `deauth_detect(&sid)` / `probe_monitor(&sid)` / `signal_monitor(bssid, ch, &sid)` | `radio-rx` | monitors |
| `deauth(bssid, client, type, ch, &sid)` | `radio-tx` | targeted deauth session |
| `deauth_broadcast(bssid, type, ch)` | `radio-tx` | single-shot broadcast deauth |
| `flood(type, bssid, ch, &sid)` | `radio-tx` | auth/assoc/probe flood |
| `beacon_spam(ssid_list_path, &sid)` | `radio-tx` | `NULL` = random SSIDs |
| `evil_twin(ssid, &sid)` | `radio-tx` | fake AP + captive portal |
| `session_stop(sid)` | — | stop any monitor/attack session |
| `channel_hop(enable)` | `radio-tx` | radio channel hopping |

The app never sees the SPI ids or byte layouts underneath — just typed calls.
This is the reference for exposing firmware to apps (see "Extending the ABI").

**`api->ble`** — full reference in `tos_api.h` (`tos_ble_api_t`). The C5 serialises
the whole Bluetooth host, so BLE is **one-owner**: any call returns
`ESP_ERR_INVALID_STATE` (BUSY) when the companion BLE link or another app holds
the radio. That is by design — an app attack can never tear down the companion's
own BLE channel.

| Call | Capability | Notes |
|------|-----------|-------|
| `scan(duration_ms)` | `radio-rx` | blocks until the scan finishes (`0` = 5 s) |
| `device_count()` / `device_get(i, &d)` | `radio-rx` | read results after `scan()`; `d` is `tos_ble_device_t` |
| `connect(addr, addr_type)` / `disconnect()` | `radio-tx` | connect / drop |
| `set_random_mac()` | `radio-tx` | MAC spoof |
| `adv_start()` / `adv_stop()` | `radio-tx` | advertising |
| `sniffer_start(&sid)` | `radio-rx` | advertisement sniffer; returns a session id |
| `spam(attack_index, &sid)` | `radio-tx` | adv spam (0 Apple Juice, 1 Sour Apple, 2 Swift Pair, 3 Samsung, 4 Android, 5 Tutti Frutti) |
| `flood(addr, addr_type, &sid)` | `radio-tx` | connect flood |
| `skimmer_detect(&sid)` / `tracker_detect(&sid)` | `radio-rx` | detectors (tracker = AirTag etc.) |
| `session_stop(sid)` | — | stop any monitor/attack session |
| `hid_start()` / `hid_stop()` | `hid` | BadBLE HID keyboard: advertise a HID peripheral, held until stop |
| `hid_is_connected()` | `hid` | is a target connected? |
| `hid_send_key(modifier, keycode)` | `hid` | one USB-HID key (send, then a zero key to release) |

---

## 5. Capabilities

An app declares what it needs; the user approves it once (persisted); each `api`
call re-checks the grant. An ungranted call returns an error, it does not crash.

| Bit | Name | Grants |
|----:|------|--------|
| `0x01` | `fs-read` | read files |
| `0x02` | `fs-write` | write files |
| `0x04` | `radio-tx` | WiFi/BT/SubGHz/LoRa/IR transmit |
| `0x08` | `radio-rx` | radio receive |
| `0x10` | `hid` | BadUSB / HID injection |
| `0x20` | `ui` | screen / LED |
| `0x40` | `hostlink` | register companion commands |
| `0x80` | `console` | register console commands |

Pass the OR of the bits your app uses as `--caps` when packing (§6). Request the
minimum: the consent prompt shows exactly what you ask for.

---

## 6. Build, sign, and package

### The `.hb` bundle

```
[ 40-byte header ][ the ELF ][ 64-byte Ed25519 signature ]
  magic "HBAP", format ver, abi major/minor, caps, name, elf_len
  signature = Ed25519(header || elf)
```

### One command

`build.sh` compiles and signs every `app_sdk/<name>/app.c`. Put your app in its own
dir (`tools/app_sdk/myapp/app.c`), optionally a `caps` file (hex, default `0x20`),
then run `./build.sh`. The script supports BSD/macOS and GNU/Linux byte counts
without GNU `stat`; its regression test also covers paths with spaces and an
external signing-key path. Output is `<name>/app.hb` — copy it to `/sdcard/apps/`.

### By hand

```sh
# 1. compile as a relocatable object (ET_REL), no PIC, relaxation off
riscv32-esp-elf-gcc -march=rv32imafc_zicsr_zifencei -mabi=ilp32f \
  -Os -ffreestanding -fno-common -mno-relax -ffunction-sections -fdata-sections \
  -I firmware_p4/components/Service/app_runtime/include \
  -c -o myapp.elf myapp.c

# 2. wrap + sign (system python; --caps is the OR of §5 bits)
/usr/bin/python3 tools/app_sdk/hb_pack.py myapp.elf myapp.hb \
  --name myapp --caps 0x20 --sign tools/app_sdk/keys/dev_ed25519.key
```

`-c` (object, not a PIE), `-mno-relax`, and `-fdata-sections` matter: the loader is
a section-based ET_REL relocator, so it needs per-section, un-relaxed relocations.

### Keys / trust store

Development builds keep the existing throwaway public key by default. A custom
trust store is generated **only in the P4 build directory**; it replaces the dev
identity rather than trusting both. Source headers, C5 firmware, SPI protocol and
bundle format remain unchanged.

```sh
# PUBLIC key: exactly 64 hexadecimal characters (32 raw Ed25519 bytes).
TOS_APP_PRODUCTION=ON TOS_APP_TRUST_PUBLIC_KEY=<public-key-hex> bash tools/build.sh p4

# Signing is separate, on the signing machine. Never commit the private seed.
TOS_APP_SIGNING_KEY=/secure/path/app-signing.seed bash tools/app_sdk/build.sh
```

`TOS_APP_PRODUCTION=ON` refuses a missing key, malformed hex, an all-zero key or
the shipped development identity (including uppercase hex). This gate validates
configuration; it does not certify custody of a real production key. No real
production identity has been provisioned yet. `TOS_APP_TRUST_PUBLIC_KEY` may also
be set without production mode for testing a custom identity. The integrated
wrapper explicitly selects the default development configuration when these
variables are absent, even when reusing a previously configured build directory.
With direct IDF builds, pass the corresponding CMake `-D` options explicitly;
CMake cache values persist until changed.

Only the public key enters the firmware. `TOS_APP_SIGNING_KEY` selects the raw
32-byte private seed consumed by `hb_pack.py`; its default is the existing dev
seed. Production bundles must be signed using the identity selected for that
firmware. Existing development-signed bundles will fail verification against a
production-only trust store. No key rotation or multi-key policy is implied.

The old `gen_key.py` is a development-only helper that **overwrites** the dev seed
and checked-in trust header. Do not use it for production provisioning. Generate
and retain the real production identity outside this repository; supply only its
public half to the firmware build. This work produces app-only candidates; use
[the reviewed High Boy deployment boundary](../highboy/README.md#flash-and-storage-boundary),
not generic flashing instructions.

---

## 7. Install, run, manage

Apps live only in `/sdcard/apps/*.hb` — the firmware ships none.

- **Manual:** copy `myapp.hb` to `/sdcard/apps/myapp.hb` (card reader / USB-MSC).
- **Companion:** `FILE_WRITE` the bundle to `/sdcard/apps/<name>.hb`, then
  `APP_INSTALL <name>` to verify the signature (see
  [`host_link/app-commands.md`](../host_link/app-commands.md)).

[NRFView](../header_spi/README.md#nrfview-reception-analyzer) is a standalone
ABI 1.24 example with channel activity, waterfall and configured nRF24 packet
reception, installed entirely through the SD card.

[ScreenView](../screenview/README.md) requires ABI 1.30 and `UI | HOSTLINK` (`0x60`).
Its Mac sender authenticates through **Bluetooth → Companion**, checks that the
installed app is already authorized, and starts it using `APP_START`. Starting the
SD app alone does not start BLE advertising, and the sender does not grant itself
permissions. Follow the ScreenView guide for macOS capture permissions, window
selection and reconnect behavior.

### Run

- **Console:** `apprun <name>`. First run needs consent: `apprun <name> grant`
  approves the app's capabilities and runs it; later runs go straight through.
- **UI:** menu -> DEV -> Apps -> pick -> OK -> Allow. Consent persists (shared with
  the console).
- **Companion:** `APP_GRANT <name>` then `APP_START <name>`.

### Manage (console)

| Command | Does |
|---------|------|
| `apps` | list running apps |
| `appstop [name]` | stop one (or the only one if unnamed) |
| `appgrant` | list stored capability grants |
| `appgrant <name> revoke` | revoke a grant (re-prompts next run) |

Up to `TOS_APP_MAX` (4) apps run concurrently.

---

## 8. Constraints and gotchas

- **No libc, no firmware headers.** Only `tos_api.h` and the `api->` calls.
- **Writable globals are fine.** `.data`/`.bss` are loaded into a separate R/W
  region; the loader fixes up cross-region references. Ordinary C works.
- **App code runs from PSRAM**, not internal RAM; the firmware and its render path
  stay in flash, so a busy app slows nothing but shares PSRAM/L2 bandwidth.
- **Signed-only.** An unsigned, tampered, or untrusted-key bundle is refused
  before it loads.
- **Capabilities gate, they don't crash.** An ungranted call returns an error.
- **Name is the identity.** Grants and `appstop`/`apps` key on the app name (the
  `.hb` base filename == the `--name` you packed). Keep it unique and <= 15 chars.
- **Per-app arena is 1 MB.** `mem_alloc` past that returns NULL; everything is
  reclaimed when the app exits.
- **Not a sandbox (yet).** Native code is trusted-by-signature; memory isolation
  (PMP W^X) and Secure Boot are the remaining hardening step (Phase 10).

---

## 9. Extending the ABI (for firmware devs)

The API only lets apps do what the firmware **exposes**. Exposing more is done in
the firmware, on purpose, as typed curated functions — never by handing apps the
internal command table. The pattern (WiFi is the worked example):

1. **Declare the surface** in `tos_api.h`: a `tos_<sys>_api_t` sub-struct of
   function pointers, and a `const tos_<sys>_api_t *<sys>;` pointer in `tos_api_t`.
   Use self-contained types (no firmware/IDF structs leak into the ABI). Bump
   `TOS_ABI_VERSION_MINOR` (additive).
2. **Implement wrappers** in `tos_api_<sys>.c`: each function checks a capability
   (`if (!tos_app_cap_check(TOS_CAP_...)) return ESP_ERR_NOT_SUPPORTED;`), then
   calls the real firmware (a service function, or `spi_bridge_send_command` to
   the C5), converting to/from the ABI's typed args. Define the
   `const tos_<sys>_api_t tos_<sys>_api_impl = { ... }` table.
3. **Wire it** in `tos_api.c`: `extern` the impl and set `.<sys> = &tos_<sys>_api_impl`.
4. **Document** the calls + their capabilities here.

`tos_api_wifi.c` is the template: connectivity wraps `wifi_service_*`; the
monitors/attacks wrap `spi_bridge_send_command(SPI_ID_WIFI_*, …)`. Each new area
(ir, subghz, ble) follows the same four steps.

---

## 10. Example apps

In [`tools/app_sdk/`](../../tools/app_sdk), each is one `app.c` you can copy:

| App | Shows |
|-----|-------|
| `hello` | minimal fire-and-forget app |
| `blink` | a daemon loop with `should_stop` |
| `counter` | writable globals + a `.data` pointer array |
| `alloc` | the memory arena (allocates, leaks, gets reclaimed) |
| `svc` | registers a console command, runs until stopped |
| `spin` | a misbehaving app (ignores stop) — exercises force-kill |
| `wifiscan` | the WiFi subsystem: `api->wifi->scan()` + typed results |
| `rfread` | ABI 1.10 NFC discovery and native LF RFID capture, with receive permission |
| `screenview` | ABI 1.30 bounded RGB332 window streaming, authenticated Host Link handlers, safe callback teardown and landscape canvas |

## Scripts and native apps

Developer → Scripts runs plain JavaScript and Lua files through the
[script interpreters](../scripts/README.md). Developer → Apps continues to run
signed `.hb` bundles for richer native applications and custom UI. The script
screen is separate from the Apps launcher and does not package script files as
`.hb` apps.

Scripts use the same host table and capability checks through `tos.call(...)`.
Their permission approval is per run, and their adapter exposes scalar values,
records and opaque handles rather than native pointers or C callbacks. See the
[script ABI reference](../scripts/README.md#shared-firmware-abi) for bindings and
limits. Native `.hb` packaging, signatures and binary ABI remain unchanged.

The internal task context supports synchronized stop/resource-loss callbacks and
an optional return-screen ID for interpreted callers. Native apps keep their
existing flags and Apps return screen. Binding uses a statically initialized
lock; if its fixed table is full, both native and script runners refuse execution
rather than running with the privileges of an unbound firmware task.

## Native NFC/RFID API (ABI 1.10)

`api->nfc->poll(&tag, timeout_ms)` performs one A/B/F/V discovery pass. Timeout
is 1–2000 ms and is checked between native probes; an in-flight probe may finish
after that deadline. It returns `ESP_ERR_NOT_FOUND` when no tag was found.
`tag.protocol` uses `tos_nfc_proto_t`, including appended `TOS_NFC_FELICA`;
UID, ATQA and SAK are copied from the native result. ABI 1.17 adds the bounded Classic 1K block read/write adapter documented below.
Emulation/session fields remain NULL: check optional function pointers before
calling them. Their on-device screens use separate native services.

`api->rfid->read(&tag, timeout_ms)` captures EM4100/EM4102 with a 40–500 ms sampling
window. `id` is ten uppercase hex characters, `raw_value` is the 40-bit payload,
`bit_count` is 40 and `card_number` is its low 32 bits. No facility interpretation
is inferred (`facility_code=0`). No write or clone operation is published.

Both require approved `TOS_CAP_RADIO_RX`, check stop before/after the broker lock,
and execute on the persistent firmware RF worker, sharing native driver, antenna
reservation and power-lock cleanup with the [companion RF backend](../host_link/rf-commands.md).
The caller may wait up to 3 seconds for the local-call lock. Antenna contention
returns `ESP_ERR_INVALID_STATE`; hardware/setup failures propagate as errors.
A new local read retries pending worker-owned cleanup; failed OFF retains the
reservation and power hold. Local calls do not authenticate a companion session,
consume its counters or emit a USB/BLE response. They do not require HOSTLINK.

Native force-kill waits for the local-call gate before deleting a task. If the
gate or SPI/UI locks cannot be obtained, it returns a timeout. Natural app exit
retries cleanup after a failed kill claim instead of remaining suspended forever.
The native ABI appends pointers after `fs`, preserving older field offsets.
SDK `build.sh` now signs bundles with the ABI version of the header it compiled
against; manual packers must specify `--abi-minor 10` for these calls.
JavaScript and Lua expose the same calls through `tos.call("nfc.poll", 500)` and
`tos.call("rfid.read", 500)`, with per-run receive permission and typed records.
Sub-GHz and LoRa observations are published in ABI 1.12 below. ABI 1.13 adds
bounded Sub-GHz RX/TX; active LoRa and asynchronous radio control remain pending.

## Native IR API (ABI 1.11)

`api->ir->receive(&code, timeout_ms)` captures a decoded remote code with
`TOS_CAP_RADIO_RX` and a 1–1000 ms timeout. `api->ir->send(&code)` sends one
decoded code with `TOS_CAP_RADIO_TX`. The table is appended after RFID, preserving
all older table offsets. Protocol values use `tos_ir_proto_t` (NEC=0 through
NEC42=11); the adapter maps to the native decoder's UNKNOWN-prefixed enum.
The code carries protocol, address, command and repeat. Extended NEC and explicit
Sony bit-count selection are not represented by this API. Raw, file and AC send
pointers were NULL in ABI 1.11; ABI 1.16 adds the raw/file/AC adapters below.
Callers must check optional pointers.

Operations check capability and cancellation before entering the local-call lock
and again after it. Hardware executes on the persistent firmware worker, so
force-killing an app waits for the same gate and cannot strand a task-owned IR
channel. A native UI/companion operation or torch blocks app acquisition. Failed
hardware teardown retains ownership; the next local IR operation retries it.
RX timeout and decode-not-found errors propagate distinctly. Local operations
never authenticate a companion or emit a transport response. See [IR ownership](../ir/README.md#app-worker-lease).

Scripts call the same table with `tos.call("ir.receive", 500)` or
`tos.call("ir.send", 0, address, command, false)`. Receive returns
`{protocol, address, command, repeat}`. Both bindings require ABI 1.11 and their
per-run RX/TX approval. Manually packed apps using IR require `--abi-minor 11`;
the SDK build script already reads that requirement from its compiled header.

## Native radio observations (ABI 1.12)

The appended `api->subghz` and `api->lora` tables expose **only**
`subghz->rx_poll(&signal)` and `lora->mesh_poll(&message)`. Both require
`TOS_CAP_RADIO_RX`, return 1 for a copied record, 0 for no new record, or a
negative `esp_err_t` on denial, cancellation or synchronization failure.
Check ABI minor >= 12 before accessing these appended pointers. In ABI 1.12 all other entries in these tables are NULL. ABI 1.13 adds the
bounded Sub-GHz operations documented below; LoRa remains observation-only.

These functions observe captures/chat already produced by native services.
Start the receiver or mesh through its native interface first; polling alone
never starts, tunes, transmits or stops a radio. Sub-GHz keeps only its latest
snapshot, so intermediate captures can be overwritten. LoRa keeps the latest
24 sent/received chat records and skips an overwritten backlog. Each app/run
has independent cursors; neither polling nor app exit consumes another client's
records or stops its radio. A newly started app can see retained history.
Protocol restarts preserve the Sub-GHz capture sequence. Strings are bounded,
owned copies; no driver pointers escape into apps.

The shared local RF gate prevents force-kill while the native result/ring mutex
is held. Polling is unavailable until that gate has been initialized. ABI 1.13 adds bounded Sub-GHz capture/transmission below. Asynchronous Sub-GHz
sessions, spectrum control, raw LoRa and mesh startup/send remain unpublished
pending ownership and teardown work under #149/#156.

Scripts use `tos.call("subghz.rx_poll")` and `tos.call("lora.mesh_poll")` through
the same tables, with RX approval. They return the signal/message record or
`null` (JavaScript) / `nil` (Lua) if there is no new record. Adapter errors raise
the normal ABI error. No production signing identity is provisioned by this API.

## Bounded Sub-GHz API (ABI 1.13)

Check `api->abi_minor >= 13` and the function pointer before calling the newly
appended `api->subghz->receive(&signal, frequency_hz, preset, timeout_ms)`.
It requires `TOS_CAP_RADIO_RX`. The 1–1000 ms acquisition budget starts after
RMT is armed. Partial callbacks feed the same copied queue and independent
1024-pulse decoder windows used by owned RX. An unknown window does not end
acquisition early: the first recognized result returns, or the latest nonempty
unknown result is selected after the acquisition deadline. No delivered pulses
returns `ESP_ERR_TIMEOUT`.

At that deadline RMT is disabled before submitting any remaining pulses already
delivered by callbacks. The call allows up to 3000 ms separately for pending
decoder jobs, then uses the existing checked cleanup wait. The acquisition budget
is therefore not a wall-clock bound on the whole API call. An unreported DMA tail
is not synthesized. Cancellation, decoding/finalization failures and cleanup
failures leave the output zeroed and the previous global RAW unchanged. Successful
results retain the exact associated RAW (at most 1024 pulses) for `get_raw`.
The app context stop hook and owner teardown cancel an in-flight call; unrelated
owners cannot cancel it. The native `Bounded RX armed` log is the acquisition
barrier for a controlled transmitter. The `subghz_capture` sample fixes OOK800;
`tos.call("subghz.receive", ...)` accepts arbitrary valid presets through this
same bounded path. These implementation corrections do not change the ABI layout.

`api->subghz->tx_raw(timings, count, frequency_hz)` requires `TOS_CAP_RADIO_TX`.
It copies 1–512 signed pulse durations: +mark/-space, 1–32767 microseconds each,
with at most 2,000,000 microseconds total. Zero, excessive counts/durations and
`INT32_MIN` are rejected. It uses the native OOK 800 kHz preset (ID 6) and waits
for RMT completion, with a 2100 ms wait limit. It does not queue a background
session or report an unfinished enqueue as successful transmission.

Both functions accept frequencies in the existing CC1101 hardware bands:
300–348, 387–464 or 779–928 MHz. This is a hardware-range check, not a regional
transmission policy. Receive preset IDs are 1=OOK270, 2=OOK650, 3=2FSK2,
4=2FSK47, 5=2FSK95, 6=OOK800; IDLE/unknown presets are refused.

Calls hold the local RF kill gate and execute hardware on the existing permanent
radio worker. The internal CC1101 lease refuses a busy native RX/TX/spectrum or
in-flight driver call. Failed cleanup keeps RMT buffers/handles, the no-sleep
hold and radio reservation on that worker; a later call retries cleanup first.
Unrelated commands, including companion commands using the same worker, cannot
reuse a retained lease. App exit does not leave pointers into its stack attached
to hardware. Setup, SPI waits and recovery add to the RX/TX wait limits above;
whole-call latency and electrical behavior still require device acceptance.

JS/Lua use the same API:

```text
tos.call("subghz.receive", 433920000, 6, 500)
tos.call("subghz.tx_raw", 433920000, "350,-700,350")
```

Capture returns the same record as `subghz.rx_poll`. Raw TX uses a strict comma
separated decimal string, at most 128 pulses within the script string limit;
empty items, spaces, trailing commas, zero or out-of-range values are errors.
The native API rechecks limits after copying the timings. Each method requires
its per-run RX/TX approval and rejects an ABI older than 1.13 before accessing
the new capture field. `rx_start`, replay/file/raw-read, retune and spectrum
session methods remain NULL; LoRa remains observation-only under #149/#156.


## Queued LoRa mesh text (ABI 1.14)

Check ABI minor >= 14 and `api->lora->mesh_send_text != NULL` before calling
`api->lora->mesh_send_text("hello")`. The app needs `TOS_CAP_RADIO_TX`; RX
permission remains separately required for `mesh_poll`. The native session must
already be running Meshtastic or MeshCore. No mesh or radio is started by this call.

The call copies 1..159 bytes into the shared four-entry native text queue under
the app cancellation gate. `ESP_OK` means accepted, not emitted or delivered;
`ESP_ERR_INVALID_ARG` rejects invalid text, `ESP_ERR_INVALID_STATE` covers an
inactive mesh, unavailable gate or stopping app, and `ESP_ERR_TIMEOUT` covers a
busy gate/chat lock or full queue. Capability denial is `ESP_ERR_NOT_SUPPORTED`.
A native poll worker consumes each item once. Backend failure is logged and
omits the outgoing chat record. App termination cannot leave dangling pointers;
an accepted item continues independently of the app. The native session persists
until reboot. Raw PHY/start/stop/RNode entries remain NULL; ABI 1.20 adds copied node access below. See the
[native queue contract](../LoRa/README.md#queued-mesh-text-submission-abi-114).

The `tools/app_sdk/mesh_text` example requests only TX capability (`0x04`) and
queues `Hello from High Boy`. Start the native mesh first. Its log reports
queue acceptance only; it does not claim delivery.


## Bounded Sub-GHz spectrum (ABI 1.15)

Check ABI minor >= 15 and `api->subghz->spectrum_capture != NULL`, then call
`api->subghz->spectrum_capture(&spectrum, center_hz, span_hz)` with RX permission.
The result is `tos_subghz_spectrum_t`: `start_hz`, `step_hz` and 80 copied `dbm`
values. Bin i is `start_hz + i * step_hz`; start is center minus floor(span/2)
and step is floor(span/80). The upper span endpoint is excluded from sampling.
The span is 80 Hz..20 MHz and its entire closed interval must fit inside one
supported band: 300–348, 387–464 or 779–928 MHz. These are driver bounds, not a
claim of regulatory eligibility or spectral resolution.

The persistent RF worker reserves the CC1101 without preemption, recovers it and
uses OOK/800 kHz preset 6. Each bin retunes in idle, enters RX, settles 400 us,
and returns the peak of three RSSI samples separated by 20 us, floored at
-130 dBm as in the native spectrum. It yields one
RTOS tick per bin. This is one synchronous sweep with no app-owned background
session. SPI/power cleanup must succeed before output is copied; every failure
leaves the caller's result zero. A native RX/TX/spectrum reservation blocks the
call. RX permission and app cancellation/readiness gates match bounded capture.

Failure codes follow the native broker/driver: invalid range/output is
`ESP_ERR_INVALID_ARG`, missing capability is `ESP_ERR_NOT_SUPPORTED`, stopping/
unready app or busy radio is `ESP_ERR_INVALID_STATE`, and lock/SPI failures are
propagated. Failed cleanup retains the worker's grant and power hold with paused
driver access until a later bounded operation can retry. Retuning/setup, bus
locks and recovery are not a hard deadline. Native spectrum snapshots are not
modified; asynchronous `spectrum_start`/`spectrum_poll` and session stop remain
NULL. No raw IQ capture, calibrated resolution or device RF acceptance is implied.


## Publication and signing acceptance

The published ABI includes self-contained Wi-Fi/BLE/NFC/RFID/IR/Sub-GHz/LoRa
records and versioned optional tables. Callers check both the minimum minor
version and the function pointer; NULL means unsupported. Publishing a type
does not promise every prospective raw/file/session operation. The current
[interface matrix](../highboy/MATRIX.md) tracks those independent additions.

`tools/app_sdk/test_signed_bundle.py` compiles the actual `tos_hb_open` with the
actual CMake-generated custom store and with the default development store. Real
libsodium verification is checked against independent Python Ed25519 signatures
using public RFC 8032 test seeds and the checked-in throwaway development seed. Tests cover v2/v3, signed header capabilities/
name, ELF bytes, v3 metadata, every signature byte, foreign identities and
truncation/length errors. Payload fixtures are never loaded or executed as apps.
No real production private/public identity is read, generated or installed.

This completes #149's publication and agreed configuration-first signing scope.
The deferred production app identity/custody and package acceptance remain #157;
optional cross-interface adapters and device acceptance remain #156. Secure Boot
and Flash Encryption use separate provisioning and remain #152.


## Complete IR adapters (ABI 1.16)

All six `api->ir` entries are now implemented. `send_raw` accepts 1..1024 signed
microsecond timings (`+mark/-space`), each 1..32767 us in magnitude, total at most
900000 us. Carrier is zero (unmodulated) or 10..100 kHz. Odd final pulses are
preserved. `get_last_raw(out, max)` returns the native global last-capture
snapshot as signed timings, not a per-app history; max is 1..1024. An undersized
buffer returns `-ESP_ERR_INVALID_SIZE` rather than a truncated success. Discard
output on error. It does not itself wait for a new frame.

`send_file(path)` requires both RX-independent `radio-tx` and `fs-read` approval.
The path must be below `/sdcard/`, less than 192 bytes, without empty, dot,
parent or backslash components. Input is bounded to 512 KiB, must contain no
embedded NUL, and must parse to exactly one supported IR signal; multi-signal
remote catalogs must be selected/exported as a single signal before replay.
Raw file signals accept at most 8192 alternating mark/space durations with the
same per-duration/total limits and a 10..100 kHz carrier. Decoded signals use
the native protocol encoder.

`send_ac` maps the ABI's six vendors and AUTO/COOL/HEAT/DRY/FAN modes explicitly
to the native enums (the native HEAT/DRY indices differ). Native encoders retain
their per-vendor temperature policy. All calls use the persistent RF worker and
the native IR lease, check capability/stop around the kill gate, propagate
hardware errors and retain symbol storage when RMT teardown fails. Subsequent
extended calls retry teardown before reusing storage. This is implementation and
host-test evidence, not electrical acceptance.


## NFC Classic block access (ABI 1.17)

`nfc.read_block(block, key_a, out)` and `nfc.write_block(block, key_a, data)`
now use the same persistent-worker backend as the companion block commands.
The bounded implementation supports Classic 1K with four-byte UIDs, SAK 08/88,
Key A (six bytes), blocks 0..63 and 16-byte payloads. Other card technologies,
UID geometries and key types are not inferred. Each call initializes/selects,
authenticates, performs one block operation and releases its antenna/power hold.
Writes reject block 0 and sector trailers before touching hardware, then read
back and compare all 16 bytes. Read requires radio-rx; write requires radio-tx.
Errors propagate, read output is zero on failure and no session is created.
Failed field-OFF/power release retains ownership for the next call or companion
RECOVER; it cannot free another UI/LF owner's reservation. Emulation/session
pointers remain NULL and need their own lifecycle implementation.


## Sub-GHz raw snapshot (ABI 1.18)

`subghz.get_raw(out, max)` copies the last successful bounded `receive` capture
or the exact RAW input paired with the latest successful owned `rx_poll`,
including undecoded windows. It requires radio-rx, accepts max 1..1024,
returns zero before the first capture, a positive timing count on success, or
`-esp_err_t`. A short output buffer fails with `-ESP_ERR_INVALID_SIZE` without
copying a prefix. This is one global snapshot, serialized by the RF kill gate,
not per-app storage and not the native asynchronous receiver's snapshot. Failed
receive/cleanup and spectrum/TX calls preserve the previous successful snapshot.
Storage is bounded to one PSRAM capture; DMA storage remains owned by the worker
until RMT teardown succeeds.


## Sub-GHz file replay (ABI 1.19)

`subghz.replay(path)` requires radio-tx **and** fs-read. It reads one complete
file under `/sdcard/` (path less than 192 bytes, no empty/dot/parent/backslash
components), at most 8192 bytes without embedded NUL. RAW and decoded captures
share the native parser; decoded replay requires a registered encoder, including
the existing decorated protocol names. Missing decoded preset uses OOK 800 kHz
for legacy files. Numeric fields must fit their destination types; decoded keys
use eight bytes with the upper four zero, matching the stored 32-bit ABI value.

The optional native `Radio` field preserves custom bandwidth/rate, deviation and
LNA/DVGA limits as four register bytes. Replay validates and copies these values
into the worker request and applies them with the base preset. Files without the
field retain preset defaults. Malformed custom configuration fails before radio
acquisition. This extends native file handling without changing the public ABI;
see the [serializer format](../SubGhz/README.md#protocol-serializer-subghz_protocol_serializer).

Decoded `Repeat` values are honored contiguously: 1..100, defaulting to 10 for
Princeton and 5 for other decoded protocols. RAW captures play once. The complete
expanded pulse train must fit 512 timings, each 1..32767 us in magnitude and
at most 2 seconds total. Count and duration limits are checked before hardware
acquisition; excessive repetition is rejected without transmitting a prefix. Frequency must fit a CC1101 supported band and preset
must be non-idle and within the native enum. Oversize, malformed or unsupported
input fails before acquiring radio hardware. The persistent worker owns the lease, TX completion and
retained RMT cleanup exactly as for `tx_raw`; no app session survives the call.
File parsing and hardware failures propagate. Return zero means native transmit
completion, not reception by a remote device. No TE-based rescaling is applied;
decoded captures use their native protocol encoder's timing policy.


## Copied LoRa node observations (ABI 1.20)

`lora.mesh_node_count()` returns an active native mesh's node count or
`-esp_err_t`. `lora.mesh_node_get(index, out)` returns a copied summary, requiring
radio-rx. Each call checks stop/host availability around the RF kill gate and
uses the backend writer lock for the copy. Errors propagate: inactive native
mesh, lock/allocation failure, invalid index and missing record are distinct.
`out` is zero on failure (when non-NULL), and successful names are terminated.
Indices are zero-based and must fit uint16.

Meshtastic summaries use long name or fallback node ID with native RSSI/SNR.
MeshCore summaries use the contact name; RSSI/SNR are zero because those values
are not stored in its contact records. Count/get are separate observations: a
list can change between calls, so callers must handle `ESP_ERR_NOT_FOUND`.
There is no retained app session or borrowed pointer, and these calls do not
start a mesh, claim the radio, or provide a stable database traversal token.
Startup/stop/raw PHY entries remain optional and NULL in this implementation.


## Owned Sub-GHz sessions (ABI 1.21)

| Entry | Contract |
| --- | --- |
| `rx_start(freq, preset, &id)` | RX approval; same band/preset bounds as receive; one owned persistent RX session |
| `rx_poll(&signal)` | Next owned decoded/unknown window (1), none (0), or negative error; native UI observation fallback when caller has no session |
| `set_frequency(freq)` | RX approval; only the owning running RX task; next window uses the frequency and old pending result is discarded |
| `spectrum_start(center, span, &id)` | RX approval; same full-band/span validation as spectrum_capture |
| `spectrum_poll(&start, &step, dbm, max)` | Only owning spectrum task; max at least 80; complete frame (80), none (0), or negative error; no partial copy |
| `session_stop(id)` | RX approval and same task/id; may be called while should_stop is set; zero after teardown, timeout while cleanup remains pending |

One global session is available. Startup returns after the first RX queue wait
or complete sweep, or setup failure; failed startup leaves id zero and
firmware-owned cleanup continues if necessary. Owned RX preserves its armed RMT
channel, DMA buffer, CC1101 lease and power hold across empty 100 ms queue waits.
Those waits do not abort an in-progress burst. Normal owned RX enables partial
DMA delivery. Its ISR copies symbols into a bounded 16-block PSRAM ring before
DMA reuse; control metadata stays in internal memory. The RF worker drains
that ring without decoding. A separate firmware task decodes immutable windows
of at most 1024 filtered pulses with 512-pulse overlap. The original 15 us
software filter remains. New arms, LAST markers and sequence discontinuities
reset overlap; no missing gap is synthesized. The 30 ms EOF threshold remains,
and EOF is rearmed directly from the callback. These changes avoid a decode
pause in reception; hardware EOF/rearm and overload can still lose edges.

Up to 64 windows, including decoded results awaiting `rx_poll`, are retained.
Ring or window saturation is an explicit terminal error, never a silent
overwrite. A fatal error invalidates pending result publication. Retune and
stop cancel publication immediately and retain storage until RMT callbacks and
an in-flight decoder have quiesced. Both startup/stop retain their 3000 ms
observation limits. DIAG modes 0 and 1 retain their original acquisition paths
for comparison. Spectrum continues to coalesce complete 80-bin sweeps.

RX and spectrum polls try the local RF lifetime gate without waiting; a busy
worker returns zero without consuming a result. Owned RX consumes queued windows
in order and updates global `get_raw` to the exact input of that returned
signal. The RAW remains at most 1024 pulses; another call can replace the global
snapshot. Errors are negative, including generic ESP_FAIL; discard output on
error. `rx_poll` clears its output first. Spectrum outputs stay untouched on
empty/error/insufficient capacity.
Calls to bounded app receive/TX/file replay/sweep are rejected while any app
session is starting/running/draining. Owned RX retains its physical radio
reservation between queue waits; native radio operations cannot adopt it.
Terminal hardware failures still report an error/resource_lost.

Task binding teardown/rebind cancels the session without waiting on hardware.
All requests, callbacks and buffers belong to firmware, so app unload does not
free in-flight DMA storage. Failed cleanup is retried before allowing reuse.
Native failure sets resource_lost; a successful new start clears it. Session IDs
are task-scoped, nonzero and never reused before reboot; stale/foreign IDs fail.
Separate calls do not freeze snapshots. Full lifecycle details and host-test
limits are in the [subsystem documentation](../SubGhz/README.md#owned-app-sessions-abi-121).


## Forced teardown and task identity

The manager quiesces UI/local-RF/SPI calls before suspending an unresponsive app.
It waits for `eTaskGetState` to confirm suspension, including cross-core yield,
then releases those locks and removes the context, sessions, grants, registrations
and app memory **before** deleting the task. Keeping its task identity allocated
until cleanup prevents an immediate task-handle reuse from receiving old cleanup.
If suspension cannot be confirmed, the manager resumes the task, releases the
locks and cleanup claim, and reports timeout without freeing the app. A stop
requested from the target's own task sets its cooperative stop flag and returns
invalid-state instead of trying to suspend/delete itself.

`tools/app_sdk/tests/test_force_stop.c` executes the production stop/helper code
with scheduler/UI/RF/SPI fixtures, including delayed suspension acknowledgement,
lock/suspension failures, self-stop and immediate task-identity reuse. Host tests
verify the ordering and rollback contract, not physical scheduler timing.


## NFC owned emulation (ABI 1.22)

The optional `nfc.emulate_start(uid, uid_len, &session)` and
`nfc.session_stop(session)` entries require radio-tx. This contract accepts only
four-byte UIDs and creates a zero-filled volatile Classic 1K image with unknown
keys, ATQA 04/00 and SAK 08; it does not load a saved dump or copy card contents.
The UID is copied before return. The originating task owns the ID; another task
or a stale ID cannot stop it. Context bind/rebind/unbind cancels the old owner's
session. Start returns an ID only after native startup succeeds. A nominal
three-second timeout leaves teardown with the persistent firmware worker, which
retains antenna/power ownership until checked shutdown succeeds. Stop remains
available after `should_stop()` becomes true.


## LoRa owned raw and mesh sessions (ABI 1.23)

Every published LoRa entry is now implemented except the deliberately unsupported
P4 RNode endpoint (#145). `configure` requires RX or TX and reserves the radio
for the caller. CR uses 5..8, BW uses native SX1262 indices, power is -9..22 dBm,
and frequency is 150..960 MHz. CRC/private sync/explicit headers and a 12-symbol
preamble are fixed. SF6 is rejected because the table has no fixed implicit-header
payload length; SF5/BW500 is also rejected. Retune/reconfigure during RX is
refused. `send(data, len)` requires TX and waits for actual TxDone (1..255 bytes,
nominal 60-second maximum plus native scheduling/SPI work); native airtime pacing
can refuse a transmission before submission. Owned RX resumes after successful
TX or a preflight refusal. A submitted TX that fails enters retained cleanup.

`rx_start(&id)` and `rx_poll(&packet)` require RX. Poll copies a valid complete
packet, returns zero for an empty ring and negative errors; corrupted packets
are skipped. `mesh_start(proto, &id)` requires TX and refuses adoption of an
already existing native stack. Private firmware tokens protect underlying mesh
ownership as well as the public per-task session IDs. Full mesh stop waits for
poll/TX workers, companion callback/transport teardown and IRQ/HAL acknowledgement
before another protocol can start. A failed cleanup retains ownership for retry.

`session_stop(id)` accepts RX or TX and remains available during cooperative
stop. Zero selects only the caller's current raw session, including TX-only
configuration; mesh requires the returned nonzero ID. Bind/rebind/unbind cancels
all prior NFC/LoRa/Sub-GHz sessions for that task. Workers and copied requests
remain in firmware, so app/script unload cannot leave app callbacks or buffers
attached to a peripheral. An unrelated task, stale ID or reused binding cannot
inherit or stop those sessions. See [LoRa](../LoRa/README.md#app-ownership-and-raw-phy-abi-123)
for the native lifecycle and validation boundary.

## External SPI/GPIO (ABI 1.24)

`api->header` requires `TOS_CAP_HEADER` (0x100). See the [header SPI contract and NRF24 example](../header_spi/README.md).

## RTL-SDR receiver (ABI 1.25)

`api->sdr` requires USB_HOST (0x200) and RADIO_RX (0x08). Start reserves a
single task-owned receiver; configure submits copied settings, get returns a
copied snapshot, stop waits for native cleanup. App unbind also stops and drains.
Other tasks cannot adopt its session. No app pointer is retained by USB or audio.
See [SDR service](../sdr/README.md) for state values, controls and limitations.

### USB GPS wardriving (ABI 1.26)

`tos_api_t.wardrive` adds a task-owned USB GPS Wi-Fi survey. See
[GPS service and Wardrive.hb](../gps/README.md) for permissions, lifecycle,
portrait UI controls and receiver compatibility. All earlier entries are unchanged.

## Sub-GHz diagnostic FIFO (ABI 1.27)

Check minor >= 27 and all four DIAG pointers before accessing the appended
entries. Older Sub-GHz table entries and the top-level API layout are preserved.
Only `radio-rx` is needed for `diag_start/read/status/close`; the optional console
export app also requests `console` (combined mask `0x84`). No transmit or file
permission is implied.

Pass `tos_subghz_diag_config_t` with a supported frequency, preset 1..6,
`duration_ms` 100..30000, `slots` 8..256, `mode` 0 (normal EOF+decode) or 1
(partial RAW, no decode), optional `rf_path` 0 (auto) or 1..4, and zero reserved
bytes. The native deadline begins at the first RMT arm attempt. It continues
independently of app polling and is checked between worker operations; the current
callback wait/decode and checked cleanup can extend the observed wall duration. Start may return an error with a nonzero session:
retain that ID to inspect/drain/close after checked cleanup.

`diag_status(id, &status)` copies counters and readbacks without accessing SPI.
`diag_read(id, &record, raw, max)` returns 1, 0 (empty), or a negative error; max
is 1..1024. A short buffer does not consume a record. `-ESP_ERR_TIMEOUT` is the
zero-wait RF-lock miss, never EOF. Record and pulse array are copied together;
there is no dependence on the legacy global `get_raw` snapshot. All calls are
owner-only; a retained dataset blocks a new owned radio session until close.

Stop with `session_stop(id)`, check phase IDLE and cleanup errors, drain until
read returns zero and status queued is zero, then call `diag_close(id)`. Retry
busy reads with a bounded delay; report incomplete export on exhaustion or other
errors. `diag_close` stops/quiesces before reclaiming storage and can be retried
on cleanup failure. App exit/force-stop uses the existing cancellation path;
the bounded read copy shares the app manager's RF-lock deletion barrier.

The [native diagnostic contract](../SubGhz/README.md#bounded-diagnostic-capture-abi-127)
defines acquisition modes, loss/tail flags, timestamps, readbacks and the limited
meaning of RSSI/callback counts. This API is a lab observation surface; mode 1
must not be treated as an improvement to normal decoding without RF validation.
