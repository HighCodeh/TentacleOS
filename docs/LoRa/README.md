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

# LoRa Application

This component implements the LoRa mesh application layer on top of the `sx1262` driver. It hosts two full mesh protocol stacks - **Meshtastic** and **MeshCore** - behind a unified session manager, plus an **RNode**-compatible KISS modem. It also bridges a companion phone app over BLE and drives the on-device chat UI.

## Overview

- **Location:** `components/Applications/LoRa/`
- **Sub-modules:** `session/`, `meshtastic/`, `meshcore/`, `rnode/`
- **Radio:** single SX1262 (see `docs/sx1262/README.md`)
- **UI screens:** `components/Applications/ui/screens/lora/`
- **BLE / Wi-Fi:** terminated on the **C5 co-processor**, reached over the SPI bridge

## Single-Owner Radio

The SX1262 is a single-owner resource. Meshtastic, MeshCore, and RNode each register their own radio callbacks and cannot run at the same time; whichever stack starts first owns the radio. Switching protocols requires a successful whole-stack stop. The session manager refuses another owner until poll/TX workers, companion callbacks/transports and the SX1262 have acknowledged teardown. A failed stop retains the reservation for retry.

Quartermaster's receive-only adapter also reserves this single-owner radio
through `lora_session_radio_reserve/release`. It configures the SX1262 directly
for one selected PHY, consumes copied RX-ring packets and releases ownership
only after checked driver/HAL teardown. It never starts or adopts a mesh stack;
busy stock sessions remain untouched. See [Quartermaster](../quartermaster/README.md).

## Split-Chip Architecture (P4 + C5)

The design is consistent across both mesh stacks:

- **The P4** owns the protocol logic, the radio, and the PhoneAPI/command state.
- **The C5** owns NimBLE (GATT service, pairing, CCCD subscribe) and the Wi-Fi/TCP server.

The two communicate over the **SPI bridge**. Each mesh stack has a "phone bridge" on the P4 that:

- Reassembles chunked StreamAPI/companion frames (`spi_mesh_chunk_hdr_t`: seq / chunk_idx / total_chunks / flags) arriving from the C5 and forwards them to the P4 PhoneAPI.
- Fragments outbound frames and pushes them to the C5.
- Polls a cached C5 status struct (`spi_mesh_status_t` / `spi_mcore_status_t`: `ble_connected`, `ble_subscribed`, `tcp_clients`, `logradio_subscribed`).
- Runs a **want-vs-actual reconcile loop** so BLE re-arms automatically after a C5 reboot.

**"Connected" vs "linked":** `ble_connected` is the raw BLE link (true before the pairing PIN is even shown). The UI/session truth is **"linked" = subscribed after encryption** - the phone has enabled notifications on the notify characteristic (a CCCD subscribe on the C5). The session and UI gate on the *subscribed* predicate, not the *connected* one.

## Session Manager (`session/`)

Native mesh sessions continue across screen changes. Node lists and the network
diagram use stable identities and distinguish recent reception from saved
contacts. Global message alerts are opt-in and defer while a modal is active.
Range presets require compatible settings across all nodes; boosted RX gain
and airtime-derived TX deadlines are checked by the SX1262 driver.


`lora_session` is a thin, protocol-agnostic facade the chat hub reads. It never calls the SX1262 directly - each stack's `app_start` brings the radio up. The session layer:

- Tracks which protocol owns the radio.
- Holds a **local chat ring** of 24 messages (in PSRAM), guarded by a mutex, with a monotonic sequence used by a cursor-based read API.
- Maps a unified node/contact list onto either Meshtastic's nodedb or MeshCore's contacts.
- Fronts the phone-bridge connect/subscribe state.

### Types

```c
typedef enum { LORA_PROTO_NONE = 0, LORA_PROTO_MESHTASTIC, LORA_PROTO_MESHCORE } lora_proto_t;
typedef struct {
  bool outgoing, has_rf;
  int16_t rssi_dbm;
  int8_t snr_db;
  lora_proto_t proto;
  char who[24], text[160];
} lora_msg_t;
typedef struct { char name[32]; int16_t rssi; float snr; } lora_node_t;
```

### API

```c
esp_err_t    lora_session_start(lora_proto_t proto);
lora_proto_t lora_session_active(void);
esp_err_t    lora_session_send_text(const char *text);
uint16_t     lora_session_msg_count(void);
uint16_t     lora_session_msg_since(uint32_t *io_seq, lora_msg_t *out, uint16_t max);
uint16_t     lora_session_node_count(void);
bool         lora_session_node_get(uint16_t idx, lora_node_t *out);
void         lora_session_on_rx_text(const char *who, const char *text);
bool         lora_session_app_connected(void);
esp_err_t    lora_session_app_connect(void);
```

- `lora_session_start` is idempotent for the same protocol; a request for a different protocol while one is running returns `ESP_ERR_INVALID_STATE`.
- `lora_session_send_text` queues a broadcast/public-channel text on the active stack (Meshtastic `0xFFFFFFFF`, MeshCore public channel `0`) and appends it to the ring as outgoing ("me") only when the native worker successfully submits it to the backend.
- `lora_session_msg_since` copies messages newer than a caller-held cursor under a single lock; passing `*io_seq == 0` snaps to the oldest retained message.
- `lora_session_on_rx_radio` records packet RSSI/SNR from native mesh RX taps. Non-radio sources such as MQTT use `lora_session_on_rx_text` and have no RF measurement.
- `lora_session_peer_key` looks up a full Meshtastic node ID or MeshCore public-key identity using copied database snapshots. It returns the stored public key and a presence flag; unknown contacts and failed reads are errors, while a known Meshtastic node without a key returns an empty key and false. It does not authenticate the peer or promise the encryption mode of a later send.
- `lora_session_tx_status` copies pending/processing state, completion count and the latest backend error. It is not a peer delivery receipt. Native message metadata does not change the signed-app wire ABI.
- `lora_session_app_connected` maps to the active stack's **`_is_subscribed()`** predicate (linked, not merely connected). `lora_session_app_connect` maps to `_phone_bridge_ble_start()`.

The native poll task performs queued transmissions, including direct messages.
The MeshCore PhoneAPI is reusable across starts; a checked bridge stop resets
the disconnected session after transport callbacks are drained. Startup and live
radio reconfiguration both select 32 preamble symbols for SF5–8 and 16 for SF9–12.
The SX1262 IRQ task only stores MeshCore RX packets in its bounded driver ring;
the 12 KiB protocol worker drains at most eight packets per poll. Signature
verification, decryption and replies therefore do not run on the 4 KiB IRQ stack.
Only the driver task consumes radio IRQs in this native MeshCore path. TX waits
for its completion callback or the five-second hardware timeout, with a 250 ms
host margin; timeout and RX-rearm failures propagate to the caller. Frames whose
airtime exceeds five seconds remain outside this TX contract.

Meshtastic selects sync word **0x24B4** (official 8-bit **0x2B**, SX126x control bits
0x44). A zero `sx1262_config_t.sync_word` preserves the existing private/public
fallback for other callers. MeshCore startup uses 32 preamble symbols at SF7/8
and 16 at SF9..12, following its current RadioLib wrapper. Reference sources:
[Meshtastic](https://github.com/meshtastic/firmware/blob/master/src/mesh/RadioLibInterface.h),
[RadioLib](https://github.com/jgromes/RadioLib/blob/master/src/modules/SX126x/SX126x_config.cpp),
[MeshCore](https://github.com/meshcore-dev/MeshCore/blob/main/src/helpers/radiolib/RadioLibWrappers.h).
These settings alone do not establish complete interoperability.

## Meshtastic Stack (`meshtastic/`)

Entry point: `esp_err_t meshtastic_app_start(void)` (call **after** `bridge_manager_init()`).

Bring-up derives `node_num` from the MAC, loads persisted preset/region (default LONG_FAST + US), brings up the SX1262 (region center frequency, preset SF/BW/CR), starts the IRQ task, initializes PKI (X25519 / Curve25519 via mbedTLS), the nodedb, the module hub, the mesh core, the PhoneAPI, and the phone bridge, then starts a poll task (mesh poll at 50 ms, module tick at 1 Hz) and requests C5 BLE advertising.

### Mesh core (`meshtastic_mesh`)

```c
esp_err_t meshtastic_mesh_init(uint32_t node_num);
esp_err_t meshtastic_mesh_start(void);
esp_err_t meshtastic_mesh_stop(void);
esp_err_t meshtastic_mesh_send(const uint8_t *pb_data, uint16_t pb_len);
void      meshtastic_mesh_poll(void);
esp_err_t meshtastic_mesh_send_nodeinfo(void);
esp_err_t meshtastic_mesh_send_text(const char *text, uint32_t to);
esp_err_t meshtastic_mesh_send_data(uint32_t to, uint8_t channel, uint8_t hop_limit,
                                    uint8_t portnum, const uint8_t *payload, uint16_t plen,
                                    uint32_t request_id, bool want_ack, bool want_response);
bool      meshtastic_mesh_retry_ack(uint32_t pkt_id, bool is_implicit);
```

### Modules (`mt_modules` + `mt_mod_*`)

The module hub dispatches decoded packets by portnum. Modules present: Admin, NodeInfo, Position, Text, Routing, TraceRoute, Telemetry, KeyVerify, NeighborInfo. Each exposes `_init(node_num)` and `_on_received(meta, payload, len)`; timer-driven ones add a tick.

```c
esp_err_t mt_modules_init(uint32_t node_num);
void      mt_modules_dispatch(const mt_packet_meta_t *meta, const uint8_t *data, uint16_t len);
void      mt_modules_tick(void);   // 1 Hz
bool      mt_parse_data(const uint8_t *data, uint16_t len, uint32_t *out_portnum,
                        const uint8_t **out_payload, uint16_t *out_payload_len,
                        uint32_t *out_request_id);
```

Per-packet metadata (`mt_packet_meta_t`) carries `from`, `to`, `id`, `channel`, `hop_limit`, `hop_start`, `rssi_dbm`, `snr_db`, `want_ack`, `want_response`, `request_id`.

Region and preset preferences have checked save APIs (`mt_region_save` and
`mt_preset_save`). Both propagate initialization, write and NVS commit errors;
writing the value alone is not reported as a completed save. They apply at the
next mesh start and do not retune an active session. The native region selector
updates its displayed selection only after a successful save, matching the preset
selector. A failed commit does not promise rollback of NVS's in-memory cache.

`mt_role_save` validates the native role ID and checks both role and matching
rebroadcast-policy writes/commits. They are separate commits, so a failure may
leave a partially applied pair; no rollback is promised. The native Router toggle
rebuilds from the actual saved state and reports the failure rather than toggling
optimistically. Roles are consulted live by the mesh, unlike region/preset tuning.
The compatibility `mt_role_set` wrapper logs errors for legacy callers.

The WebUI exposes these native catalogs and checked saves only during an owned
Meshtastic session; see [Host Link LoRa](../host_link/lora-commands.md).
`tools/host_link/test_meshtastic_preferences.py` exercises the production save
functions with ASan/UBSan and a simulated NVS backend: invalid IDs, uninitialized
storage, write failures, each commit failure, role-to-policy mapping and retry.
These checks do not establish physical RF behavior.

Channel setters (`mt_channel_set`, `mt_channel_disable`, `mt_channel_set_id`)
serialize writers with nonblocking admission; concurrent writes return
`ESP_ERR_INVALID_STATE` for retry. They prepare the complete candidate table in
explicit PSRAM, check crypto and NVS write/commit results, then publish under a
short critical section. Failed updates leave the active table unchanged. NVS
commit failure is not a guarantee of on-flash rollback after a power loss.
Initialization uses the same admission and rejects failed/malformed reads instead
of replacing them with defaults; only an absent blob creates the default channel.
The mesh startup propagates initialization errors.

`mt_channel_snapshot` copies a slot into caller-owned storage. Hash lookup and
primary-key access copy the key; no pointer to mutable channel storage escapes.
Native UI, admin replies, PhoneAPI, MQTT configuration and mesh crypto use these
copies. Flash I/O and crypto run outside the snapshot critical section, so readers
can continue using the old table during persistence. The temporary PSRAM table is
freed on every outcome, and no internal-RAM fallback is used.

The native channel screen reports failed rename/disable saves instead of a success
toast. The host channel fixture covers invalid slots/roles, primary demotion,
allocation/crypto/persistence failures, unchanged state after failure, reads during
commit and rejected reentrant writes. Locks/PSRAM/NVS are host doubles, not a
multicore hardware stress test. The WebUI channel list and Create/Rename/Disable
actions use this service through the owner-gated [Host Link adapter](../host_link/lora-commands.md).
`mt_channel_rename` preserves active credentials inside the serialized update;
unused slots receive a random key and secondary role. The native rename action
also uses it, avoiding a read-then-write race on the old key/role.

Supporting modules: `meshtastic_nodedb` (node database, favorites/ignore/mute, next-hop learning), `meshtastic_channels` (channel PSKs and hashes), `meshtastic_pki` / `meshtastic_crypto_pki` (Curve25519 encrypt/decrypt), `meshtastic_pkt_history` (dedup / relayer tracking), `meshtastic_mqtt`, `meshtastic_wifi`, `meshtastic_regions`, `meshtastic_presets`, `meshtastic_roles`, plus vendored `unishox2` text compression.

### Traceroute (`mt_mod_traceroute`)

A traceroute request is a zero-payload Data packet on the TraceRoute port with `want_response` set.

```c
#define MT_TRACE_MAX_HOPS 8
void mt_mod_traceroute_init(uint32_t node_num);
void mt_mod_traceroute_on_received(const mt_packet_meta_t *meta, const uint8_t *payload, uint16_t len);
esp_err_t mt_mod_traceroute_start(uint32_t to);
void mt_mod_traceroute_cancel(void);
bool mt_mod_traceroute_is_pending(void);
bool mt_mod_traceroute_get_result(uint32_t *out_hops, int *out_count, uint32_t *out_target);
```

- `mt_mod_traceroute_start(to)` returns the queueing result, rejects concurrent or foreign-owned requests, and clears pending state when enqueueing fails. Native Back/timeout cancels its own wait; already queued RF packets cannot be recalled. Owned start/cancel and synchronized snapshots expose the same service to Companion without sharing its results with the physical screen.
- `mt_mod_traceroute_on_received` validates the complete `RouteDiscovery` payload before publishing a result or sending a reply. Truncated/overflowing varints, out-of-range lengths, invalid fields and misaligned packed fixed32 lists are rejected; unknown supported scalar fields are skipped within bounds. If the decoded hop list matches the pending request (reply addressed to us, from the target), the hops are captured into module-static state and `_get_result` reports them. If this node is itself the request destination, it appends its own node number to the route and sends the reply. Non-terminal hop forwarding relies on the mesh core's flood rebroadcast.
- `mt_mod_traceroute_snapshot_t` copies pending/ready, target and up to eight hops under the service lock. The legacy native getter wraps the snapshot using the native owner. Initialization and cancellation clear stale results. The traceroute screen is `lora_traceroute_ui`. Responses must match source, destination and the nonzero request ID registered before enqueueing. Missing or stale request IDs are ignored. The mesh allocator produces nonzero unique IDs across concurrent callers (until 32-bit wrap). The tracked-send callback runs synchronously before queue admission and may reject a canceled generation.

The production parser fixture (`tools/host_link/test_meshtastic_traceroute.py`)
passes under ASan/UBSan with truncated inputs, malformed lengths, overflow and
bounded randomized payloads. Envelope dispatch also preserves `want_response` and
`request_id` from Data; malformed envelopes never reach a module. The envelope
fixture checks metadata propagation and concurrent packet ID allocation. The
tracked-send fixture compiles the production sender with mocked queue/crypto
dependencies and checks pre-enqueue registration, canceled admission and queue
failure propagation. These
are host validations, not RF interoperability.

### PhoneAPI (`meshtastic_phoneapi`)

Implements the official PhoneAPI handshake as a state machine (`phoneapi_state_t`: MyInfo -> Metadata -> DeviceUIConfig -> Channels -> Config -> ModuleConfig -> FileManifest -> own NodeInfo -> other NodeInfos -> complete-id -> packets).

```c
esp_err_t phoneapi_init(uint32_t node_num);
esp_err_t phoneapi_on_toradio(const uint8_t *pb_data, uint16_t pb_len);
uint16_t  phoneapi_poll_fromradio(uint8_t *out_buf, uint16_t max_len);
bool      phoneapi_has_data(void);
void      phoneapi_push_packet(const uint8_t *mp_bytes, uint16_t mp_len);
void      phoneapi_disconnect(void);
```

### BLE phone-app connectivity

On the P4, `meshtastic_ble` is a thin shim forwarding to `meshtastic_phone_bridge`; the real NimBLE host and GATT service run on the C5.

```c
esp_err_t meshtastic_phone_bridge_init(void);
esp_err_t meshtastic_phone_bridge_ble_start(void);
esp_err_t meshtastic_phone_bridge_ble_stop(void);
bool      meshtastic_phone_bridge_is_connected(void);   // ble_connected || tcp_clients
bool      meshtastic_phone_bridge_is_subscribed(void);  // ble_subscribed || tcp_clients
```

- **NimBLE arbitration:** the P4 never owns NimBLE. `_ble_start()` sends a BLE-init request to the C5 over the SPI bridge; a notify task reconciles desired vs actual C5 state (re-arming BLE after a C5 reboot) and polls status. Because only one LoRa stack runs at a time, only one bridge ever issues BLE-init; cross-app BLE arbitration (mesh vs host-link vs HID) lives on the C5, which avoids tearing NimBLE out from under an active app.
- **Pairing PIN:** for Meshtastic the passkey is generated randomly on the C5 per pairing (display-only IO capability, MITM + bonding) and logged there. It is **not** shown on the P4 chat screen.
- **Linked-on-subscribe gating:** `_is_connected()` is true at the raw BLE link; `_is_subscribed()` is true only after the phone subscribes (CCCD notify enabled on the FromNum characteristic, after encryption). Fromradio data is only pushed to the phone while a BLE client is connected or a TCP client is present.

The C5 Meshtastic TCP worker uses a PSRAM stack and an internal TCB. Startup
checks task creation and removes its mDNS service if creation fails. Stop waits
up to three seconds for the worker to close both sockets before deleting the
task; timeout retains ownership and rejects reinitialization. A recursive send
mutex serializes socket use/close, including transport callbacks. Nonblocking
socket setup is checked so an unsuccessful `fcntl` cannot leave stop waiting
on a blocking receive. The mutex/completion semaphore persist across sessions.
Host lifecycle tests cover allocation failure, timeout/retry and socket cleanup;
real TCP/BLE coexistence still requires hardware validation.

Other module surfaces (used by the UI/config screens): `meshtastic_mqtt` (`_init/_publish/_is_connected/_get_snapshot/_stop`; see [MQTT](../mqtt/README.md)), `meshtastic_wifi`, region/preset/role selection (`mt_region_*`, `mt_preset_*`, `mt_role_*` with `MT_ROLE_ROUTER` / `MT_ROLE_CLIENT`).

## MeshCore Stack (`meshcore/`)

Entry point: `esp_err_t meshcore_app_start(void)` (call **after** `bridge_manager_init()`).

Bring-up initializes libsodium, brings up the SX1262 with MeshCore defaults (915 MHz, SF10, BW 250 kHz, CR 4/5, +20 dBm, preamble 16 at SF10), loads or creates an Ed25519 identity (32-byte seed persisted in NVS, default node name "Highboy"), initializes the core with five router callbacks, the companion PhoneAPI, and the phone bridge, then starts a poll task (50 ms) and requests C5 BLE advertising.

The five router callbacks bridge radio events to both the phone and the local ring: new advert, group text (`lora_session_on_rx_text("ch%u", ...)`), direct message (`lora_session_on_rx_text(contact-name or "dm", ...)`), ACK confirmation, and path update.

### Core (`meshcore`)

Constants include `MESHCORE_MAX_CONTACTS 32`, `MESHCORE_MAX_CHANNELS 8`, `MESHCORE_PUBLIC_CHANNEL 0`, `MESHCORE_TEXT_MAX 160`. Key surface used by the app/session:

- `meshcore_init`, `meshcore_start` / `_stop` / `_poll`
- `meshcore_set_node_name`, `meshcore_set_advert_latlon`, `meshcore_send_advert` / `_throttled` (10 s cooldown)
- `meshcore_channel_snapshot` / `_save` / `_rename`, `meshcore_send_grp_txt(channel_idx, text)`
- Contacts: `meshcore_contacts_array`, `meshcore_contacts_count`, `meshcore_contact_find` / `_find_by_hash` / `_upsert` / `_remove` / `_reset_path`
- `meshcore_send_direct_msg(peer_pub_key, text, timestamp, attempt, out_expected_ack)` - X25519 ECDH + AES-128 + HMAC-SHA256
- `meshcore_set_radio_params` / `_get_radio_prefs`, `meshcore_set_unix_time` / `_get_unix_time`, `meshcore_set_relay` / `_get_relay`

Identity/contact/channel structs (`meshcore_identity_t`, `meshcore_contact_t`, `meshcore_channel_t`) are defined in `meshcore.h`.

MeshCore channel readers copy synchronized snapshots, including PhoneAPI and the
RX/TX router. Writers use nonblocking serialized admission and a temporary PSRAM
candidate table, publish only after checked NVS commit, and leave the active table
unchanged on allocation, crypto or persistence failure. Rename preserves an active
key; creating an unused slot generates a random key. Only an absent NVS blob creates
defaults; other read errors fail initialization. This guarantee is for the channel
table, not all contact/dedup storage, and does not promise power-loss atomicity for NVS.
The native UI and authenticated Companion use the same checked services.
`tools/lora_nodes/test_nodes.py` exercises concurrent snapshots, failed commit,
reentrant writers and failed allocation with actual database code and host fakes.


### Companion PhoneAPI (`meshcore_phoneapi`)

Unlike Meshtastic's FSM, the outbound path is a **registered callback** invoked synchronously from command handlers and push helpers.

```c
esp_err_t meshcore_phoneapi_init(void);                 // loads/generates the 6-digit PIN from NVS
void      meshcore_phoneapi_set_outbound(meshcore_phoneapi_outbound_cb_t cb, void *ctx);
uint32_t  meshcore_phoneapi_get_pin(void);              // 6-digit BLE pairing PIN
void      meshcore_phoneapi_on_disconnect(void);
void      meshcore_phoneapi_on_inbound(const uint8_t *buf, uint16_t len);   // dispatches CMD_* opcodes
void      meshcore_phoneapi_push_new_advert(const meshcore_contact_t *contact);
void      meshcore_phoneapi_push_channel_msg(uint8_t ch, uint8_t path_len, uint32_t ts, int8_t snr, const char *text);
void      meshcore_phoneapi_push_contact_msg(const uint8_t peer_pub_key[32], uint8_t path_len,
                                             uint8_t txt_type, uint32_t ts, int8_t snr, const char *text);
void      meshcore_phoneapi_push_send_confirmed(uint32_t ack_crc, uint8_t snr);
void      meshcore_phoneapi_push_path_updated(const meshcore_contact_t *contact);
```

### Phone bridge (`meshcore_phone_bridge`)

```c
esp_err_t meshcore_phone_bridge_init(const char *name_prefix);  // NULL -> "Highboy-MC"
esp_err_t meshcore_phone_bridge_stop(void);
esp_err_t meshcore_phone_bridge_ble_start(void);
esp_err_t meshcore_phone_bridge_ble_stop(void);
bool      meshcore_phone_bridge_is_connected(void);   // ble_connected
bool      meshcore_phone_bridge_is_subscribed(void);  // ble_subscribed
```

Same C5-terminated model as Meshtastic (chunked reassembly, status polling task, reconcile loop that survives C5 reboots). Two differences worth noting:

- **Pairing PIN:** MeshCore uses a **fixed, device-persisted 6-digit PIN** (from `meshcore_phoneapi_get_pin()`), passed to the C5 at BLE-init and injected on the passkey-display event. This PIN **is** rendered on the P4 chat connect screen.
- **Linked-on-subscribe gating:** `ble_connected` flips at the raw link; `ble_subscribed` flips only after encryption and the app subscribing to the notify characteristic (CCCD subscribe on the TX characteristic, on the C5).

## Chat UI (`ui/screens/lora/`)

`lora_chat_ui` is a single-screen state machine.

```c
void ui_lora_chat_open(void);        // opens on the protocol picker
void ui_lora_chat_open_chat(void);   // opens directly on the chat conversation
```

Views: **Protocol picker** (MeshCore / Meshtastic) -> **Home** -> { Connect App, Nodes, Chat, Configs }. Home also links out to the sibling screens: Channels, Position, Telemetry, Secure DM, Traceroute and MQTT (Meshtastic only; each its own screen under `ui/screens/lora/`).

- **Home** offers Chat first and shows the saved region/preset for Meshtastic. The protocol picker does not assign a fixed frequency to a protocol.
- **Nodes** shows either a radial "map" of node pins with RSSI-colored links or a scrolling list, both fed by `lora_session_node_count()` / `lora_session_node_get()`.
- **Chat** shows the selected protocol's recent sent/received messages. Its composer sends to the primary Meshtastic channel or MeshCore channel 0; selecting a node does not turn this composer into a direct message. Use Secure DM for that.
- The themed layout reflows in portrait/landscape. Received radio messages show packet RSSI/SNR; non-radio messages explicitly lack RF data. Outgoing records mean successful backend submission, never inferred peer delivery.
- The 500 ms timer copies at most eight records per tick. Both the service ring and rendered rows are bounded to 24 entries. UP/DOWN browse history without following new arrivals; RIGHT returns to the latest, and an unread badge counts arrivals while browsing.
- OK opens the keyboard. Queue rejection keeps the draft for retry; native backend errors appear in the composer status. History is volatile and lasts until restart.
- `ui_lora_chat_close` stops UI timers without stopping the persistent mesh. The screen delete event is a fallback. The shared keyboard supports an initial draft and uses live display dimensions.
- **Configs** (Meshtastic only) offers Region / Preset selectors and a Router-mode toggle.
- **Connect** calls `lora_session_app_connect()`, polls `lora_session_app_connected()` every second, and shows the pairing PIN (MeshCore only).

Starting a protocol runs `lora_session_start(proto)` on a background task pinned to the radio core; if a different protocol already owns the radio the UI prompts to reboot to switch.

## RNode Modem (`rnode/`)

`rnode/` shares the SX1262 driver but is **not** a mesh protocol - it is an **RNode-compatible KISS/serial modem** (Reticulum RNode firmware emulation, reporting v1.52). A host running Reticulum drives the radio over KISS-framed serial. It is mutually exclusive with the mesh stacks (same single-owner radio), but it is started independently of `lora_session` (it is not one of the `lora_proto_t` values).

```c
esp_err_t rnode_init(const sx1262_hal_t *hal);   // KISS engine + serial + SX1262 hookup
esp_err_t rnode_start(void);                      // IRQ task + continuous RX
void      rnode_poll(void);                        // drains serial, runs KISS decoder, dispatches
const rnode_radio_cfg_t *rnode_get_radio_cfg(void);
const rnode_stats_t     *rnode_get_stats(void);
```

Defaults: 915 MHz, BW 125 kHz, SF8, CR 4/5, +17 dBm. The legacy-named `lora_rnode_ui` screen currently runs the receive-only radio lab.

## Native radio laboratory

`session/lora_lab` provides a receive-only SX1262 engineering session with
SF7/BW125/CR4/5 and a private sync word. It validates the chip, samples RSSI,
counts packets and CRC/header errors, and exposes bounded packet prefixes to the
UI. It does not transmit. Starting is refused while a protocol session, lab
worker or SX1262 owner is active. The worker uses `SYS_PRIO_BACKGROUND` on
`SYS_CORE_RADIO` and releases its power lock during cleanup.

## Mesh transmit pacing

Both meshes now pass through the driver's [shared airtime guard](../sx1262/README.md#shared-transmit-airtime-guard).
Relays, retries and acknowledgements consume the same budget as locally generated
messages. A denied transmission returns `ESP_ERR_TIMEOUT`; this does not imply a
packet was emitted. Existing mesh send/retry behavior handles that failure, with
no new claim of guaranteed delivery. The [MQTT bridge](../mqtt/README.md) now
runs over the C5 station and feeds validated inbound text into chat. A usable
P4 RNode transport is explicitly unsupported in this board profile; see the
transport decision below.

## RNode transport decision for High Boy P4

RNode/KISS remains unavailable in this board profile until a separate transport
is implemented and validated. The inherited S3 UART0 transport hardcodes
GPIO43/44, which are **P4 SDMMC CLK/CMD**, and cannot be activated safely here.
`rnode_serial_is_supported()` returns false on P4; init/read/write fail before
accessing UART, and `rnode_init()` rejects before touching the SX1262. The native
USB companion interface is already framed/authenticated and cannot simply be
reassigned to raw KISS. No alternate pins are guessed. Other target behavior is
preserved. The radio-lab screen remains receive-only, with corrected tutorial
text. This resolves the immediate transport choice; enabling a usable P4 RNode
endpoint remains pending implementation and hardware acceptance.

The decision requested by #145 is to keep the inherited UART RNode endpoint
disabled on High Boy P4. GPIO43/44 belong to SDMMC, so enabling that endpoint
would conflict with storage. The existing menu remains a receive-only radio lab;
it does not advertise KISS/Reticulum support. Adding a future usable endpoint
requires a separate board-safe USB or other transport design and validation.
The current issue scope does not imply that such an endpoint is already usable.
Physical airtime, MQTT/network and shared-radio acceptance remain #156.

## App chat observations

ABI 1.12 publishes read-only `lora.mesh_poll` for signed apps and JS/Lua,
requiring RX permission. It copies the native 24-record chat ring with a private
cursor per app/run. Its first mutex publication is atomic across UI, mesh and
app callers; overwritten records are skipped and sequence wrap is handled.
Polling does not start a mesh or claim the SX1262. ABI 1.14 adds queued text
submission to an already active session as described below. Startup, teardown,
At that checkpoint raw PHY and RNode entries remained NULL; ABI 1.20 adds copied
node access below, and ABI 1.23 implements raw/mesh lifecycle while retaining
the explicit P4 RNode exclusion.
See the [ABI contract](../app_sdk/README.md#native-radio-observations-abi-112).


## Queued mesh text submission (ABI 1.14)

Native chat, companion chat and signed apps now submit copied text through the
same four-entry queue. Messages contain 1..159 bytes plus the terminator;
empty, unterminated within 160 bytes or longer text is rejected. A full queue or
busy chat mutex returns `ESP_ERR_TIMEOUT` without dropping an older message.
The active protocol is published atomically only after startup succeeds, and
concurrent mesh startup calls are refused while a start is in progress.

Only the selected protocol's native poll task consumes the queue, at most one
message per iteration, outside the chat mutex. App memory is never retained by
the radio or mesh task. Backend submission failure consumes the item, logs the
error and creates no outgoing chat record; it is not retried automatically.
Success appends a chat record using the existing backend semantics. In
particular, Meshtastic success means admission to its own TX queue, not airtime
or delivery. All actual transmissions retain the shared SX1262 airtime guard.

`lora.mesh_send_text` requires TX capability and an already started native
Meshtastic or MeshCore session. `ESP_OK` means queue acceptance, including for
the native UI and companion command. Stopping an app does not retract an
accepted message or stop the native mesh. Starting/switching/stopping protocols,
raw LoRa control and shared-radio startup/cleanup arbitration remain separate
work under #149; this queue does not resolve those existing lifecycle limits.


## Copied mesh node observations (ABI 1.20)

The native node list now uses `lora_session_nodes_snapshot` instead of borrowing
a mutable backend entry. Meshtastic and MeshCore writers and copy operations
share a separate, atomically published database mutex (50 ms acquisition limit),
independent of the chat ring lock. Count and one record are read together under
the database lock. The existing telemetry/chat UI and companion sender lookup
inherit these copied summaries. Borrowed backend pointer getters remain native
owner-thread interfaces; they are not the app-facing contract.

ABI 1.20 adds RX-gated `mesh_node_count` and `mesh_node_get`, also available in
JavaScript/Lua. They require an active native mesh and do not start or stop one.
Names are bounded and terminated even for non-terminated persisted data.
Meshtastic supplies its native RSSI/SNR; MeshCore contact summaries have no
stored RSSI/SNR and report zero for those fields. Separate calls do not freeze
the database: node indices may change after insertion/removal. See the
[ABI contract](../app_sdk/README.md#copied-lora-node-observations-abi-120).

MeshCore direct-message/path processing now decrypts against copied contact
records. Path updates re-resolve the public key while locked, so removal or
replacement cannot redirect an update to a reused slot. Callbacks execute after
the database lock is released. Init allocation/lock failures propagate from
`mc_db_init` through `meshcore_init`.

## Mesh receive parser bounds

Group/direct text and path ciphertext lengths are checked against their actual
160/200-byte plaintext buffers **before** calling the existing crypto helper.
Direct-message ACK hashing bounds its text scan to the decrypted length instead
of requiring an incoming NUL. Meshtastic User parsing checks length-delimited
fields using remaining input length and checks fixed32 availability before
advancing, preventing arithmetic wrap and reads beyond malformed protobuf data.
No cipher, key, wire format or airtime policy changed.

`python3 tools/lora_nodes/test_nodes.py` compiles the actual databases, session
copy routines and receive handlers with ASan/UBSan and concurrent readers/writers.
NVS, cryptography, radio and FreeRTOS calls are explicit host fixtures; these
tests establish parser/ownership boundaries, not RF or cryptographic acceptance.
Startup/teardown/raw PHY app adapters remain separate code work.


## App ownership and raw PHY (ABI 1.23)

Native mesh, the receive lab, console diagnostics and app raw PHY now reserve a
single radio token before initialization. An app mesh start refuses adoption of
an existing native stack, including the same protocol. Its private firmware
owner token prevents native/stale cleanup from stopping a different stack.
`lora_session_stop_owned` validates that token; a completed stop permits switching
MeshCore/Meshtastic without reboot. The original native start remains idempotent
only for the same ready native-owned stack.

Teardown stops the stack poll worker, unregisters/drains companion stream
callbacks, waits for the transport reconciliation worker, and confirms C5 BLE/
TCP stop before clearing bridge state. Meshtastic also waits for its separate TX
worker. SX1262 teardown waits for the actual IRQ-task acknowledgement and a
successful standby command before removing its SPI device. Failed acknowledgement,
SPI removal, transport stop or power release retains ownership for retry. The
native lab and console diagnostics use this same reservation.

The app `lora.configure` entry reserves a raw session with explicit headers,
CRC, private sync and a 12-symbol preamble. Frequency is 150..960 MHz, CR 5..8,
power -9..22 dBm, and BW uses SX1262 indices. SF5 and SF7..12 are supported;
SF6 needs a fixed implicit-header length absent from this ABI and is rejected.
SF5/BW500 is also rejected by the native driver contract. Configuration requires
RX or TX permission; sending requires TX, and continuous RX/polling requires RX.
Native airtime pacing is preserved. `send` waits for actual TxDone, or reports
failure/timeout (at most 60 seconds plus native scheduling/SPI work); it resumes
owned RX after a completed TX or a preflight refusal. Accepted TX that later
fails enters checked cleanup. Poll copies one valid packet (1..255 bytes), skips
CRC/header failures, returns zero for no packet, and propagates native errors.

`rx_start` and `mesh_start` return task-owned IDs. `session_stop(0)` selects the
caller's current raw session, including a configured TX-only session. A mesh stop
requires its nonzero ID. App/script unbind detaches ownership and schedules
firmware cleanup; no app code or borrowed buffer remains registered with the
radio. The unsupported P4 RNode transport remains unpublished (#145).
Host tests use explicit HAL/IRQ/C5 fixtures and real thread synchronization;
paired hardware RF/mesh/transport performance remains unverified.

## ESP-IDF v6.1 compatibility

Meshtastic and MeshCore retain their existing wire cryptography while using
public PSA APIs for AES, SHA-256 and HMAC. Meshtastic X25519 now uses PSA key
agreement instead of a handwritten big-integer ladder, retaining raw 32-byte
key encoding and SHA-256 of the shared secret. Its CCM nonce, shortened tag
and extra-nonce fields are unchanged. MeshCore retains libsodium for Ed25519
and its Ed25519-to-X25519 conversion. Crypto failures abort affected sends or
receive processing instead of forwarding unencrypted or unauthenticated data.

P4 disables hardware AES on the pinned v6.1 SDK because its PSA driver does not
implement the advertised CCM operation. The software PSA backend is exercised
by `tools/crypto/test_psa.py`; device timing remains to be measured.

MeshCore key agreement rejects invalid peer points, clears failed output and
propagates failure to senders; receive matching skips invalid contacts. The host
regression checks shared-secret agreement and invalid/null input handling using
real libsodium.

## CPU buffer memory placement

The bounded P4 Meshtastic packet-history and phone-log rings and MeshCore
deduplication table use external BSS (PSRAM). Existing locks, capacities and
packet ordering are unchanged; no ISR or SPI DMA storage is relocated.

## Shared fixed-position settings

Meshtastic fixed position exposes a synchronized `mt_mod_position_snapshot()` and
checked `mt_mod_position_set_fixed()` / `mt_mod_position_remove_fixed()` results.
The native screen and Companion use this same runtime state. Writers serialize;
failed NVS writes or erase/commit keep the previous runtime position. Startup
clears stale coordinates before publishing a validated stored position. Invalid
or unreadable storage does not silently become a new default. See the
[Companion position contract](../host_link/lora-commands.md#meshtastic-fixed-position)
for wire format, validation and current test limitations.

MeshCore advertisement coordinates also use checked persistence and a synchronized
latitude/longitude/enabled snapshot. `meshcore_set_advert_latlon()` returns
`esp_err_t`; native UI and PhoneAPI do not report a successful save on failure.
The `adv_position` blob replaces separate coordinate writes, with read-only legacy
fallback only when that blob is absent. See the
[MeshCore coordinate contract](../host_link/lora-commands.md#meshcore-advertisement-coordinates)
for migration and downgrade behavior. Host fixtures verify failed writes preserve
runtime coordinates and do not request an advertisement.

## Radio Lab ownership

The receive-only diagnostic exposes `lora_lab_start_owned()`, nonblocking
`lora_lab_stop_owned()` and owner-scoped counter reset. The existing native entry
points use a separate native owner. A worker that finishes retains its session
reservation until the owner acknowledges stop; foreign sessions cannot adopt it.
Failed task creation retains ownership if releasing the radio reservation fails,
so the owner can retry cleanup. Companion retirement polls this cleanup without
blocking its command worker for the native stop timeout. See the
[Radio Lab wire contract](../host_link/lora-commands.md#receive-only-radio-lab).
