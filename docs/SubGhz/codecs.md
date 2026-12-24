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

# Sub-GHz protocol codecs

The [SubGhz application](README.md#protocol-codecs) owns the P4 codec registry,
frame parsing and pulse processing under
[Applications/SubGhz/protocols](../../firmware_p4/components/Applications/SubGhz/protocols).
The registry contains 68 original non-streaming entries and six additional
payload codecs. With the native RAW recorder, the catalog has 75 entries.
BinRAW supports file replay and explicitly requested offline burst classification.
Synthetic RSSI boundaries delimit the supplied pulse buffer. Automatic detection
skips BinRAW so an unrecognized capture still falls back to RAW.

## Credits

The protocol algorithms, bit operations and Manchester helpers build on work by
**RogueMaster**, the [Flipper Zero firmware contributors](https://github.com/flipperdevices/flipperzero-firmware)
and the original protocol authors. The base catalog follows RogueMaster revision
`4670a4cbe84a6e540eaaec5f9f943bfa8fee048a`. The adapted sources retain the
[GNU GPL v3.0 license](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/LICENSE)
and individual credits. The HIGH CODE LLC notice covers TentacleOS contributions.

- Each original [protocol module](../../firmware_p4/components/Applications/SubGhz/protocols/codecs)
  identifies its [RogueMaster source](https://github.com/RogueMaster/flipperzero-firmware-wPlugins/tree/4670a4cbe84a6e540eaaec5f9f943bfa8fee048a/lib/subghz/protocols).
  The local names `chamb_code`, `holtek_th12x` and `subghz_keeloq_frame` correspond
  to `chamberlain_code`, `holtek_ht12x` and `keeloq_common`, respectively.
- The [bit operations](../../firmware_p4/components/Applications/SubGhz/protocols/subghz_bits.c)
  and [parser types](../../firmware_p4/components/Applications/SubGhz/protocols/subghz_bits.h)
  draw on the [decoder, encoder and math blocks](https://github.com/RogueMaster/flipperzero-firmware-wPlugins/tree/4670a4cbe84a6e540eaaec5f9f943bfa8fee048a/lib/subghz/blocks)
  and the [Manchester and level-duration helpers](https://github.com/RogueMaster/flipperzero-firmware-wPlugins/tree/4670a4cbe84a6e540eaaec5f9f943bfa8fee048a/lib/toolbox).
- The [frame and timing fields](../../firmware_p4/components/Applications/SubGhz/protocols/subghz_codec.h)
  follow `blocks/generic.h` and `blocks/const.h` under
  [lib/subghz](https://github.com/RogueMaster/flipperzero-firmware-wPlugins/tree/4670a4cbe84a6e540eaaec5f9f943bfa8fee048a/lib/subghz).
  The [key records](../../firmware_p4/components/Applications/SubGhz/protocols/subghz_keys.h)
  adapt fields from `subghz_keystore.h` and `subghz_keystore_i.h` to bounded P4 storage.
- The separate [KeeLoq diagnostics](../../firmware_p4/components/Applications/SubGhz/subghz_keeloq.c)
  and [header](../../firmware_p4/components/Applications/SubGhz/include/subghz_keeloq.h)
  credit the [Momentum firmware contributors](https://github.com/next-flip/momentum-firmware)
  (GPLv3). TentacleOS adapted portions of `lib/subghz/protocols/keeloq_common.c`
  and `keeloq.c` on 2026-09-01 (`c319b0fa`, `4e2dd568`). The original import
  records no Momentum revision.
- [PPA](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/ppa.c)
  and [Holtek HT6P20B](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/holtek_ht6p20b.c)
  share framing and payload rules adapted from @xMasterX and the Unleashed contributors,
  [unlshd-098](https://github.com/DarkFlippers/unleashed-firmware/tree/unlshd-098/lib/subghz/protocols),
  `ppa.c` and `holtek_ht6p20b.c`.
- [Paired pulses](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/paired_frames.c)
  adapts timing and framing from the Momentum and Flipper Zero contributors,
  [mntm-012](https://github.com/Next-Flip/Momentum-Firmware/tree/mntm-012/lib/subghz/protocols),
  `star_line.c`, `kia.c` and `scher_khan.c`.
- [POCSAG](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/pocsag.c)
  adapts the rate windows, sync checks and message layout from Xtreme Firmware contributors,
  [XFW-0053_02022024](https://github.com/Flipper-XFW/Xtreme-Firmware/blob/XFW-0053_02022024/lib/subghz/protocols/pocsag.c).
  All six payload codecs were adapted on 2026-12-24 under GPLv3. They use the
  TentacleOS workspace and keep protocol-specific fields in the shared `.sub` contract.

The following contributors and references are named in the protocol sources.
The table preserves the distinction between authorship, fixes and technical help.

| Protocol | Upstream credits |
| --- | --- |
| Allstar Firefly | `@jlaughter` and `@xMasterX` (MMX, adaptation) |
| Beninca ARC, Ditec GOL4 | `@xMasterX` (MMX) and `@zero-mega` |
| Elplast, Feron, Hay21, KeyFinder, Marantec24, Nord ICE, Revers_RB2, Roger, Treadmill37 | `@xMasterX` (MMX) |
| GangQi | `@xMasterX` (MMX), with help from `@Skorpionm`, `@Drone1950` and `@mishamyte` |
| Hollarm | `@xMasterX` (MMX), with support from `@Skorpionm` |
| Honeywell Sec | HTotoo, with help from LiQuiDz, decoding references from `rtl_433` and Logan Lamb, and fixes by `@xMasterX` |
| Hormann BiSecur, X10 | CodeAllNight (`@CodeAllNight`) shared a BiSecur fix and authored the X10 decoder |
| Jarolift | `@xMasterX` (MMX), d82k and Steffen (`@bastelbudenbuben`) |
| Phoenix_V2 | `@Skorpionm`, `@xMasterX` and `@RocketGod-git` |

**TentacleOS modifications.** On 2026-12-23, the P4 integration moved the
algorithms into the application registry with native frame handling, field
parsing and a bounded workspace. It retained the local
[Princeton timing rule](#princeton-pulse-ambiguity). On 2026-12-24, the P4
port standardized private parser and encoder fields and consolidated BinRAW
segment handling. These structures are internal to the application. A `.sub`
file stores explicit fields such as `Bit_RAW` and `Data_RAW`, independent of
the C type names and memory layout.

## Integration and maintenance

The single ordered list in
[subghz_protocol_registry.c](../../firmware_p4/components/Applications/SubGhz/protocols/subghz_protocol_registry.c)
binds exact file names to the existing `subghz_protocol_t` callbacks. Order resolves
ambiguous bursts. A receive-only entry has no encoder. `subghz_codec.c` runs
the selected operations, bounds inputs, merges neighboring pulses of equal
polarity and publishes complete results. `subghz_frame.c` handles shared frame
layouts. `subghz_fields.c` reads and writes protocol fields. The application
serializer owns file headers, carrier and radio metadata. The codecs never
access CC1101, RMT, LVGL or the SPI bridge.

Modules under `codecs/` export one operations descriptor per protocol and keep their
state machine private. Fixed layouts use the shared frame reader and waveform
builder. Protocols with extra state embed `subghz_codec_state_t` first.
The native workspace owns the state and pulse buffers. No Furi environment,
Flipper UI, SDK allocator aliases, copied source tree or external generator is
needed. File compatibility still requires exact identifiers such as
`FuriHalSubGhzPresetOok650Async`.

The frame reader accepts the key length requested by the codec. BiSecur
reads and writes all 22 bytes directly. Nice FloR-S owns the extra `Data`
field of its 72-bit variant. For compatibility the receive-only X10
formatter rejects incomplete or overlong keys for a 32-bit frame but can
still show metadata at other declared widths. A description alone does
not establish that a file can be transmitted.

When updating a protocol, review its reference changes and adapt only the
relevant timings, fields or state machine. Preserve the original notices,
record the source path and revision, and date the local changes.
For a new entry, add its descriptor and ordered registry row, update the table
and add independently checked vectors. The Applications component and host
tests both collect the sources recursively. Reconfigure through
`./tools/build.sh p4 --test` after source changes.

### Added payload codecs

The six additional entries run after the base catalog. Each checks the complete
framing sequence, publishes decoded fields and has a replay encoder. A successful
decode still does not authenticate a transmitter or prove that a receiver will
accept a rolling-code frame.

- **PPA** decodes the four slow and three fast 28-bit sections, exposes the
  22-bit serial, two-bit button and inferred 12-bit rolling counter, and replays
  the paired 56-bit frame.
- **Holtek_HT6P20B** decodes the 28-bit address/button/anti-code word after the
  required repeated frames, preserves measured `TE`, and transmits eight static
  repetitions.
- **Star Line** decodes the 64-bit on-air KeeLoq key into fixed part, serial and
  button. If the bundled KeeLoq manufacturer asset identifies the key, the
  counter and manufacturer are also saved; otherwise the complete key remains
  replayable as `Unknown`.
- **KIA Seed** decodes the 61-bit frame into serial, button and counter fields,
  retaining the original key for replay.
- **Scher-Khan** accepts the 35, 51, 57, 63, 64, 81 and 82-bit variants. The
  51-bit dynamic variant exposes serial, button and counter; other variants are
  classified and replayed without truncating the 81/82-bit key.
- **POCSAG** recognizes 512, 1200 and 2400 baud, reconstructs the RIC, function
  and alphanumeric/numeric message, and builds a preamble, sync, address,
  BCH/parity codewords and idle tail for transmission.

All six use the same `subghz_data_t`, host-link, WebUI, native UI, console and
`.sub` serializer paths. Protocol-specific fields are the source of truth for
values wider than the legacy `raw_value` summary.

### Princeton pulse ambiguity

The upstream Princeton decoder's short/long timing windows overlap. A recorded
868.35 MHz OOK270 capture of the public lab key `5AA55A`, with nominal TE250,
contained complete frames whose long marks had shortened into that overlap.
The upstream decision order selected zero even when the mark was longer than
the space. This was also observed in reference RM `392a65c3`.

The [Princeton decoder](../../firmware_p4/components/Applications/SubGhz/protocols/codecs/princeton.c)
disambiguates only pairs accepted by both windows. A mark/space contrast of
at least 3:2 selects the longer half as the long pulse. Smaller contrasts
are rejected as ambiguous. The original
absolute timing bounds, header/guard handling, 24-bit length and repeated nonzero
code check remain. Unambiguous pairs retain their original decisions. The
decoder estimates TE from measured durations and preserves each original pulse.
This policy does not repair missing edges or
preserve decoder state between separate capture blocks.

## Memory and lifecycle

Each codec operation holds a process-wide atomic guard and a temporary 512 KiB
PSRAM arena. The registry tries one decoder at a time and reclaims its storage
before trying the next. The key reader can hold up to 512 entries inside this
arena for automatic detection and dynamic protocols. The registry writes the
result directly to the caller's `subghz_data_t` after confirming the frame fits.
No internal-RAM fallback is used. The arena is
released on success, malformed input, allocation failure and internal bounds errors.
Large input processing yields periodically to FreeRTOS. The radio worker still owns
capture cancellation, RX shutdown and transmission. A competing codec request
returns `ESP_ERR_INVALID_STATE`. The guard also protects shared protocol state and cached tables.

Decoded results retain up to 1024 bytes of complete protocol fields and a 96-byte
key string. Oversized serialization is rejected, allowing native Read to retain RAW
instead of saving truncated protocol data. File encoding reserves 16 KiB for protocol text, including the
terminator and any fields added during preparation. RAW files use the independent streaming reader and are not limited
by that text buffer. A failed encoder publishes zero valid output pulses.

`subghz_protocol_registry_describe()` reads a capture and runs the selected
formatter inside the same guarded PSRAM workspace. It does
not invoke the encoder or transmit. The native replay owns a separate optional
1 KiB PSRAM description until freed. Unsupported or oversized descriptions fall back
to basic metadata without blocking replay.

## Files, assets and capabilities

RCSwitch and decorated legacy protocol names are no longer registered. Files use
exact upstream names, complete Key bytes and protocol-specific fields such as
Data, Seed, Manufacture, TE and Guard_time. The existing Highboy frequency/preset
and custom Radio metadata remain supported. Hardware capabilities, antenna paths
and regional TX restrictions are not changed by a codec name.

The keystore accepts both `hex:type:name` rows and Highboy's existing
Manufacturer / Key (Hex) / Type asset format. It first reads
`/sdcard/config/subghz/keeloq_mfcodes.txt` and falls back to
`/assets/config/subghz/keeloq_mfcodes.txt` in bundled flash assets.
A codec alone cannot supply missing manufacturer secrets or seeds.
Nice FloR-S and Alutech additionally require appropriate plaintext binary lookup
tables at `/sdcard/subghz/assets/nice_flor_s` and
`/sdcard/subghz/assets/alutech_at_4n`. Encrypted Flipper device-bound table files are
rejected. These optional tables are not installed
by an application-only flash. Protocols remain subject to their upstream
receive/transmit and key/table requirements.

Native Send encodes a loaded file once and repeats that prepared waveform while
held. Rolling encoders may advance a code during preparation. The native replay
layer does not persist counter updates across separate loads.
Do not assume generic rolling-code remote pairing or replay
acceptance from codec availability alone.

## Catalog

The table lists registry capabilities in detection order. Physical interoperability requires board tests.

| Protocol | Decoder | Encoder |
| --- | --- | --- |
| GateTX | Yes | Yes |
| KeeLoq | Yes | Yes |
| Nice FLO | Yes | Yes |
| CAME | Yes | Yes |
| Prastel | Yes | Yes |
| Faac SLH | Yes | Yes |
| Nice FloR-S | Yes | Yes |
| CAME TWEE | Yes | Yes |
| CAME Atomo | Yes | Yes |
| Nero Sketch | Yes | Yes |
| iDo 117/111 | Yes | No |
| Hormann HSM | Yes | Yes |
| Nero Radio | Yes | Yes |
| Somfy Telis | Yes | Yes |
| Somfy Keytis | Yes | Yes |
| Princeton | Yes | Yes |
| Linear | Yes | Yes |
| Security+ 2.0 | Yes | Yes |
| Security+ 1.0 | Yes | Yes |
| MegaCode | Yes | Yes |
| Holtek | Yes | Yes |
| Cham_Code | Yes | Yes |
| Power Smart | Yes | Yes |
| Marantec | Yes | Yes |
| BETT | Yes | Yes |
| Doitrand | Yes | Yes |
| Phoenix_V2 | Yes | Yes |
| Honeywell Sec | Yes | Yes |
| Honeywell | Yes | Yes |
| Magellan | Yes | Yes |
| Intertechno_V3 | Yes | Yes |
| Clemsa | Yes | Yes |
| Ansonic | Yes | Yes |
| SMC5326 | Yes | Yes |
| Holtek_HT12X | Yes | Yes |
| LinearDelta3 | Yes | Yes |
| Dooya | Yes | Yes |
| Alutech AT-4N | Yes | Yes |
| KingGates Stylo4k | Yes | Yes |
| BinRAW | Yes | Yes |
| Mastercode | Yes | Yes |
| X10 | Yes | No |
| Hormann BiSecur | Yes | Yes |
| Legrand | Yes | Yes |
| Dickert_MAHS | Yes | Yes |
| GangQi | Yes | Yes |
| Marantec24 | Yes | Yes |
| Hollarm | Yes | Yes |
| Hay21 | Yes | Yes |
| Revers_RB2 | Yes | Yes |
| Feron | Yes | Yes |
| Roger | Yes | Yes |
| Elplast | Yes | Yes |
| Treadmill37 | Yes | Yes |
| Beninca ARC | Yes | Yes |
| Jarolift | Yes | Yes |
| Ditec GOL4 | Yes | Yes |
| Doorbell32 | Yes | Yes |
| KeyFinder | Yes | Yes |
| KeyFinder2 | Yes | Yes |
| Nord ICE | Yes | Yes |
| Allstar Firefly | Yes | Yes |
| Telcoma/Cardin EDGE | Yes | Yes |
| Cardin S508 | Yes | No |
| Freezer | Yes | Yes |
| Faac TM | Yes | Yes |
| Proteco | Yes | Yes |
| BelKorn | Yes | Yes |
| PPA | Yes | Yes |
| Holtek_HT6P20B | Yes | Yes |
| Star Line | Yes | Yes |
| KIA Seed | Yes | Yes |
| Scher-Khan | Yes | Yes |
| POCSAG | Yes | Yes |

## Validation

`python3 tools/highboy/test_workspace.py -- python3 tools/highboy/test_subghz.py`
compiles the production codecs, registry, serializer and replay with ASan and
UBSan. OpenSSL supplies the host AES primitive (`OPENSSL_ROOT` selects its
installation). ESP-IDF uses PSA Crypto. The host simulates the radio and uses
temporary files for storage.

`tools/highboy/test_subghz_codecs.c` freezes one synthetic input per base protocol
against the previous P4 implementation at `1ffe8b90`. The suite compares names,
order, dynamic and TX flags, result codes, pulse counts, signed pulse
fingerprints, descriptions and serialized fields. It also checks automatic
detection. The Freezer and Faac TM test bursts match CAME and Holtek_HT12X
respectively before reaching their named decoders. These two fixtures preserve
the original precedence when timing windows overlap. Some inputs intentionally
exercise rejection, including missing fields or optional assets. These checks
are independent of the registry list and require no reference checkout.

Additional synthetic round-trip tests exercise all six codecs through named and
automatic lookup, decoded metadata, description, malformed-field rejection and
the transmit path, including Scher-Khan's wide key variants and POCSAG message
content.
The optional `--capture` argument to the host test reports automatic recognition
of a local RAW fixture without printing its contents or using radio hardware.

The measured 909-pulse Princeton fixture must decode to `5AA55A`. Tests also
cover the 3:2 boundary, absolute timing windows, measured TE, incomplete and
mismatching frames, noise, and nominal keys. BinRAW tests cover right-aligned
file segments, missing TE, output capacity, short bursts, repeated gaps and
exact pulse round trips. Other cases cover 44-bit Hormann,
72-bit Nice, 176-bit BiSecur, X10 key lengths, RAW streaming and ownership,
both keystore formats, AES
known-answer vectors, contention and recovery after workspace exhaustion.
These checks cannot establish on-air timing, range or behavior with every
manufacturer key and optional lookup table.
